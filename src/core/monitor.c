#include "core/monitor.h"
#include "core/conn_state.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/logger.h"
#include "core/review.h"
#include "detect/blocklist.h"
#include "detect/detector.h"
#include "detect/verdict_cache.h"
#include "scan/inode_map.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EG_RECENT_BLOCKS 64

static const struct eg_config *g_cfg;
static const struct eg_policy *g_policy;
static int g_use_llm;

// 스택 크기 초과 방지
static struct eg_conn_table g_table;
static struct eg_inode_map g_imap;

// 최근 차단 요청한 inode, 대응 완료 전 같은 연결 중복 요청 방지
static unsigned long g_recent_blocks[EG_RECENT_BLOCKS];
static int g_recent_next;

static void handle_conn(const struct eg_conn *c);
static void carry_over(const struct eg_conn_entry *prev);
static void refresh_verdict(struct eg_conn_entry *e);
static void block_reverse_shell(const struct eg_conn *c, pid_t shell_pid);
static void judge_new(const struct eg_conn *c, const struct eg_proc_info *pi,
                      struct eg_judgement *j);
static void judge_with_llm(const struct eg_conn *c,
                           const struct eg_proc_info *pi,
                           struct eg_judgement *j);
static void apply_cached(const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         const struct eg_cache_key *key,
                         struct eg_judgement *hit);
static void set_judgement(struct eg_judgement *j, enum eg_verdict v,
                          const char *source, const char *reason,
                          const char *reason_ko);
static void record(const struct eg_conn *c, const struct eg_proc_info *pi,
                   const struct eg_judgement *j, time_t first_seen);
static int block_requested(unsigned long inode);


void monitor_init(const struct eg_config *cfg, const struct eg_policy *policy,
                  int use_llm)
{
    g_cfg = cfg;
    g_policy = policy;
    g_use_llm = use_llm;
}

void monitor_scan(void)
{
    eg_conn_table_reset(&g_table);
    if (parse_tcp_table("/proc/net/tcp", &g_table) < 0)
        return;
    parse_tcp_table("/proc/net/tcp6", &g_table); // IPv6 비활성 시 무시

    if (build_inode_map(&g_imap) < 0)
        return;

    // 이번 스캔의 연결 목록을 새로 작성해 웹 스레드에 공개
    conn_state_begin();
    for (int i = 0; i < g_table.n_conns; i++) {
        const struct eg_conn *c = &g_table.conns[i];
        if (is_outbound(&g_table, c))
            handle_conn(c);
    }
    conn_state_commit();

    review_expire(time(NULL));
}


static void handle_conn(const struct eg_conn *c)
{
    // 연결 이후 셸이 소켓을 넘겨받는 경우 대비, 강한 신호는 매 스캔 검사
    pid_t shell_pid = detect_reverse_shell(&g_imap, c);
    if (shell_pid > 0) {
        block_reverse_shell(c, shell_pid);
        return;
    }

    // 루프백 연결은 판정, 목록, 로그에서 제외
    if (is_loopback_dst(c))
        return;

    // 직전 스캔에 있던 연결은 판정 유지
    const struct eg_conn_entry *prev = conn_state_prev(c->inode);
    if (prev != NULL) {
        carry_over(prev);
        return;
    }

    pid_t pid = inode_map_find(&g_imap, c->inode);
    if (pid < 0)
        return; // 권한 부족 또는 이미 종료
    if (pid == getpid())
        return; // egrixd 자신의 LLM API 연결

    struct eg_proc_info pi;
    if (get_proc_info(pid, &pi) < 0)
        return;

    struct eg_judgement j;
    judge_new(c, &pi, &j);
    record(c, &pi, &j, time(NULL));
}

/**
 * 직전 판정을 이번 목록으로 복사
 * LLM 판정 대기(PENDING)나 사용자 확인 대기(REVIEW)면 결과 도착 여부 확인
 */
static void carry_over(const struct eg_conn_entry *prev)
{
    struct eg_conn_entry e = *prev;
    if (e.judgement.verdict == EG_VERDICT_PENDING ||
        e.judgement.verdict == EG_VERDICT_REVIEW)
        refresh_verdict(&e);
    conn_state_add(&e);
}

/**
 * 판정 캐시에 저장된 결과로 대기 상태 갱신
 * PENDING은 워커의 LLM 판정, REVIEW는 대시보드의 사용자 결정(core/review)
 */
static void refresh_verdict(struct eg_conn_entry *e)
{
    struct eg_cache_key key;
    cache_key_make(&key, &e->conn, e->exe);

    struct eg_judgement hit;
    if (verdict_cache_lookup(&key, &hit) < 0)
        return;
    if (hit.verdict != EG_VERDICT_PENDING)
        e->judgement = hit;
}

static void block_reverse_shell(const struct eg_conn *c, pid_t shell_pid)
{
    struct eg_proc_info pi;
    if (get_proc_info(shell_pid, &pi) < 0)
        return;

    struct eg_judgement j;
    set_judgement(&j, EG_VERDICT_BLOCK, "rule",
                  "Interactive shell I/O is redirected to a remote host.",
                  "대화형 셸의 입출력이 원격 호스트로 연결되어 있습니다.");
    j.confidence = 1.0;
    snprintf(j.category, sizeof(j.category), "reverse_shell");
    judgement_add_signal(&j, "shell process");
    judgement_add_signal(&j, "stdin/stdout bound to this TCP connection");

    const struct eg_conn_entry *prev = conn_state_prev(c->inode);
    record(c, &pi, &j, prev ? prev->first_seen : time(NULL));

    // 기록은 매 스캔, 출력과 차단 요청은 연결당 1회 (대응 완료 전 재검출 대비)
    if (block_requested(c->inode))
        return;

    event_judgement(c, &pi, &j);
    if (engine_submit_block(c, &pi, &j) < 0)
        event_brief(EG_LOG_ERROR, "ERROR", c, &pi,
                    "block queue full, request dropped",
                    "차단 대기열이 가득 차 요청 누락");
}

// 새 연결 판정: 허용 목록 검사 후 해당 없으면 LLM 판정 요청
static void judge_new(const struct eg_conn *c, const struct eg_proc_info *pi,
                      struct eg_judgement *j)
{
    const char *reason;
    const char *reason_ko;
    enum eg_verdict v = detect_policy(g_policy, c, pi, &reason, &reason_ko);
    if (v == EG_VERDICT_PENDING) {
        judge_with_llm(c, pi, j);
        return;
    }

    set_judgement(j, v, "rule", reason, reason_ko);
    event_brief(EG_LOG_DEBUG, eg_verdict_str(v), c, pi, reason, reason_ko);
}

/**
 * 차단 목록 적중 시 즉시 차단, 캐시 적중 시 저장된 판정 적용,
 * 둘 다 아니면 LLM 판정 큐에 추가 (결과는 다음 스캔의 refresh_verdict에서 반영)
 * 같은 키가 판정 중이면 대기 (PENDING 예약으로 중복 호출 방지)
 */
static void judge_with_llm(const struct eg_conn *c,
                           const struct eg_proc_info *pi,
                           struct eg_judgement *j)
{
    if (blocklist_match(pi, j) == 0) {
        // 이전에 차단한 프로그램의 다른 목적지 접속
        snprintf(j->source, sizeof(j->source), "blocklist");
        event_judgement(c, pi, j);
        engine_submit_block(c, pi, j);
        return;
    }

    struct eg_cache_key key;
    cache_key_make(&key, c, pi->exe);

    if (verdict_cache_lookup(&key, j) == 0) {
        apply_cached(c, pi, &key, j);
        return;
    }

    set_judgement(j, EG_VERDICT_PENDING, "LLM", "awaiting LLM verdict",
                  "LLM 판정 대기");

    if (!g_use_llm) {
        judgement_set_reason(j, "LLM disabled", "LLM 사용 안 함");
        event_brief(EG_LOG_INFO, "PENDING", c, pi,
                    "no matching rule, LLM disabled",
                    "일치하는 규칙 없음, LLM 사용 안 함");
        return;
    }
    if (!verdict_cache_reserve(&key))
        return; // 다른 스레드가 같은 키를 먼저 예약

    if (engine_submit_judge(c, pi, &key) < 0) {
        verdict_cache_remove(&key);
        judgement_set_reason(j, "judge queue full", "판정 대기열이 가득 참");
        event_brief(EG_LOG_WARN, "PENDING", c, pi, "judge queue full, skipped",
                    "판정 대기열이 가득 차 판정 생략");
        return;
    }

    const char *msg = "no matching rule, sent to LLM";
    const char *msg_ko = "일치하는 규칙 없음, LLM 판정 요청";
    if (g_cfg->hold == EG_HOLD_ALL) {
        msg = "no matching rule, sent to LLM, process held";
        msg_ko = "일치하는 규칙 없음, LLM 판정 요청, 프로세스 일시정지";
    }
    event_brief(EG_LOG_INFO, "PENDING", c, pi, msg, msg_ko);
}

/**
 * 저장된 판정 출력, BLOCK이면 이번 연결도 차단 요청, REVIEW면 결정까지 보류
 * 출처는 저장된 출처 뒤에 "(cached)" ("LLM(cached)", "user(cached)" 등)
 */
static void apply_cached(const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         const struct eg_cache_key *key,
                         struct eg_judgement *hit)
{
    if (hit->verdict == EG_VERDICT_PENDING)
        return; // 같은 키 판정 진행 중, 결과는 refresh_verdict에서 반영

    char source[sizeof(hit->source)];
    snprintf(source, sizeof(source), "%s", hit->source);
    // 캐시에 저장되는 출처는 "LLM", "user", "timeout" (7자 이하)
    snprintf(hit->source, sizeof(hit->source), "%.7s(cached)", source);
    event_judgement(c, pi, hit);

    if (hit->verdict == EG_VERDICT_BLOCK)
        engine_submit_block(c, pi, hit);
    else if (hit->verdict == EG_VERDICT_REVIEW)
        review_hold(c, pi, key, 0);
}

static void set_judgement(struct eg_judgement *j, enum eg_verdict v,
                          const char *source, const char *reason,
                          const char *reason_ko)
{
    memset(j, 0, sizeof(*j));
    j->verdict = v;
    snprintf(j->source, sizeof(j->source), "%s", source);
    judgement_set_reason(j, reason, reason_ko);
}

// 이번 스캔 목록에 연결과 판정 기록
static void record(const struct eg_conn *c, const struct eg_proc_info *pi,
                   const struct eg_judgement *j, time_t first_seen)
{
    struct eg_conn_entry e;
    conn_entry_fill(&e, c, pi, j, first_seen);
    conn_state_add(&e);
}

// 최근 요청 목록에 있으면 1, 없으면 기록 후 0
static int block_requested(unsigned long inode)
{
    for (int i = 0; i < EG_RECENT_BLOCKS; i++) {
        if (g_recent_blocks[i] == inode)
            return 1;
    }

    g_recent_blocks[g_recent_next] = inode;
    g_recent_next = (g_recent_next + 1) % EG_RECENT_BLOCKS;
    return 0;
}
