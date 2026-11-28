#include "core/review.h"
#include "core/conn_state.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/logger.h"
#include "scan/proc_info.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

struct held_entry {
    struct eg_cache_key key;
    struct eg_conn conn;
    struct eg_proc_info proc;
    pid_t pid;
    time_t since;
};

static const struct eg_config *g_cfg;
static int g_monitor;
static int g_hold;

// 워커, 스캔, 웹 스레드가 함께 사용 (g_lock)
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct held_entry g_held[EG_REVIEW_MAX_HELD];
static int g_n_held;

static int find_entry(unsigned long inode, struct eg_conn_entry *out);
static void load_proc(const struct eg_conn_entry *e, struct eg_proc_info *pi);
static int take_held(const struct eg_cache_key *key, time_t expired_before,
                     struct held_entry *out);
static void release_held(const struct held_entry *h,
                         const struct eg_judgement *j,
                         unsigned long blocked_inode);
static void resolve_key(const struct eg_cache_key *key,
                        const struct eg_judgement *j,
                        unsigned long blocked_inode);
static void decide_by_timeout(const struct held_entry *h);


void review_init(const struct eg_config *cfg, int monitor)
{
    g_cfg = cfg;
    g_monitor = monitor;
    g_hold = cfg->hold != EG_HOLD_NO;
}

enum eg_review_result review_decide(unsigned long inode, int allow,
                                    const char *who)
{
    struct eg_conn_entry e;
    if (find_entry(inode, &e) < 0)
        return EG_REVIEW_NOT_FOUND;
    if (e.judgement.verdict != EG_VERDICT_REVIEW)
        return EG_REVIEW_NOT_AWAITING;

    // 공개 목록은 다음 스캔에 갱신되므로 먼저 저장된 결정이 있는지 확인
    struct eg_cache_key key;
    struct eg_judgement cached;
    cache_key_make(&key, &e.conn, e.exe);
    if (verdict_cache_lookup(&key, &cached) == 0 &&
        cached.verdict != EG_VERDICT_REVIEW)
        return EG_REVIEW_NOT_AWAITING;

    // LLM의 분류와 판단 근거는 남기고 판정, 출처, 사유만 교체
    struct eg_judgement j = e.judgement;
    j.verdict = allow ? EG_VERDICT_ALLOW : EG_VERDICT_BLOCK;
    j.confidence = 1.0;
    j.downgraded = 0;
    snprintf(j.source, sizeof(j.source), "user");
    char en[EG_REASON_LEN];
    char ko[EG_REASON_KO_LEN];
    snprintf(en, sizeof(en), "%s in review by %s.",
             allow ? "Allowed" : "Blocked", who);
    snprintf(ko, sizeof(ko), "검토 후 사용자가 %s (%s)",
             allow ? "허용" : "차단", who);
    judgement_set_reason(&j, en, ko);

    struct eg_proc_info pi;
    load_proc(&e, &pi);

    if (!allow && engine_submit_block(&e.conn, &pi, &j) < 0)
        return EG_REVIEW_QUEUE_FULL;

    verdict_cache_store(&key, &j);
    event_judgement(&e.conn, &pi, &j);
    resolve_key(&key, &j, allow ? 0 : e.conn.inode);
    return EG_REVIEW_OK;
}

void review_hold(const struct eg_conn *c, const struct eg_proc_info *pi,
                 const struct eg_cache_key *key, pid_t held_pid)
{
    if (!g_hold) {
        engine_release(held_pid, 1);
        return;
    }

    // 이미 다른 요청이 멈춰 둔 프로세스면 0, 그 요청이 재개 담당
    pid_t pid = held_pid != 0 ? held_pid : engine_hold(pi->pid);
    if (pid == 0)
        return;

    pthread_mutex_lock(&g_lock);
    int added = g_n_held < EG_REVIEW_MAX_HELD;
    if (added) {
        struct held_entry *h = &g_held[g_n_held++];
        h->key = *key;
        h->conn = *c;
        h->proc = *pi;
        h->pid = pid;
        h->since = time(NULL);
    }
    pthread_mutex_unlock(&g_lock);

    if (!added) {
        engine_release(pid, 1);
        log_warn("review: too many held processes, %s(%d) not held",
                 proc_name(pi->exe, pi->comm), (int)pid);
        return;
    }
    log_info("review: %s(%d) held until decision (%ds)",
             proc_name(pi->exe, pi->comm), (int)pid, g_cfg->review_timeout);
}

void review_expire(time_t now)
{
    struct held_entry h;
    while (take_held(NULL, now - g_cfg->review_timeout, &h) == 0)
        decide_by_timeout(&h);
}


// 공개 목록에서 inode 연결을 찾아 복사, 없으면 -1
static int find_entry(unsigned long inode, struct eg_conn_entry *out)
{
    int found = -1;
    int count;

    conn_state_rdlock();
    const struct eg_conn_entry *list = conn_state_list(&count);
    for (int i = 0; i < count; i++) {
        if (list[i].conn.inode == inode) {
            *out = list[i];
            found = 0;
            break;
        }
    }
    conn_state_unlock();
    return found;
}

/**
 * 이벤트 출력용 프로세스 정보
 * 프로세스가 이미 끝났으면 연결 항목에 저장한 값으로 채움
 */
static void load_proc(const struct eg_conn_entry *e, struct eg_proc_info *pi)
{
    if (get_proc_info(e->pid, pi) == 0)
        return;

    memset(pi, 0, sizeof(*pi));
    pi->pid = e->pid;
    snprintf(pi->comm, sizeof(pi->comm), "%s", e->comm);
    snprintf(pi->user, sizeof(pi->user), "%s", e->user);
    snprintf(pi->exe, sizeof(pi->exe), "%s", e->exe);
    snprintf(pi->cmdline, sizeof(pi->cmdline), "%s", e->proc.cmdline);
    snprintf(pi->cwd, sizeof(pi->cwd), "%s", e->proc.cwd);
}

/**
 * 보류 목록에서 항목 하나를 꺼내 out에 복사
 * key가 있으면 같은 키, 없으면 expired_before 이전에 보류한 항목
 * 반환값: 꺼내면 0, 없으면 -1
 */
static int take_held(const struct eg_cache_key *key, time_t expired_before,
                     struct held_entry *out)
{
    int found = -1;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_n_held; i++) {
        int match = key != NULL
            ? memcmp(&g_held[i].key, key, sizeof(*key)) == 0
            : g_held[i].since <= expired_before;
        if (!match)
            continue;
        *out = g_held[i];
        g_held[i] = g_held[--g_n_held]; // 마지막 항목으로 빈자리 채움
        found = 0;
        break;
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}

/**
 * 보류한 프로세스에 결정 반영
 * BLOCK이면 차단 요청 후 멈춘 상태 그대로 대응기가 kill (monitor 모드는 재개)
 * blocked_inode는 이미 차단 요청한 연결, 같은 연결이면 다시 요청하지 않음
 */
static void release_held(const struct held_entry *h,
                         const struct eg_judgement *j,
                         unsigned long blocked_inode)
{
    int blocked = 0;
    if (j->verdict == EG_VERDICT_BLOCK) {
        blocked = h->conn.inode == blocked_inode ||
                  engine_submit_block(&h->conn, &h->proc, j) == 0;
    }
    engine_release(h->pid, !blocked || g_monitor);
}

// 같은 키로 보류 중인 프로세스 모두에 결정 반영
static void resolve_key(const struct eg_cache_key *key,
                        const struct eg_judgement *j,
                        unsigned long blocked_inode)
{
    struct held_entry h;
    while (take_held(key, 0, &h) == 0)
        release_held(&h, j, blocked_inode);
}

/**
 * 시간 안에 결정이 없으면 review_default 판정을 저장하고 같은 키 전체에 반영
 * 그 사이 결정이 저장됐으면 저장된 판정을 따름
 */
static void decide_by_timeout(const struct held_entry *h)
{
    struct eg_judgement j;
    int cached = verdict_cache_lookup(&h->key, &j) == 0;
    if (cached && j.verdict != EG_VERDICT_REVIEW) {
        release_held(h, &j, 0);
        return;
    }
    if (!cached)
        memset(&j, 0, sizeof(j)); // 캐시에서 밀려난 경우

    enum eg_verdict v = g_cfg->review_block ? EG_VERDICT_BLOCK
                                            : EG_VERDICT_ALLOW;
    j.verdict = v;
    j.confidence = 1.0;
    j.downgraded = 0;
    snprintf(j.source, sizeof(j.source), "timeout");
    char en[EG_REASON_LEN];
    char ko[EG_REASON_KO_LEN];
    snprintf(en, sizeof(en), "No decision within %ds, %s.",
             g_cfg->review_timeout,
             v == EG_VERDICT_BLOCK ? "blocked" : "allowed");
    snprintf(ko, sizeof(ko), "%d초 안에 결정이 없어 %s", g_cfg->review_timeout,
             v == EG_VERDICT_BLOCK ? "차단" : "허용");
    judgement_set_reason(&j, en, ko);

    verdict_cache_store(&h->key, &j);
    event_judgement(&h->conn, &h->proc, &j);
    release_held(h, &j, 0);
    resolve_key(&h->key, &j, 0);
}
