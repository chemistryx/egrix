#include "core/review.h"
#include "core/conn_state.h"
#include "core/engine.h"
#include "core/event.h"
#include "detect/verdict_cache.h"
#include "scan/proc_info.h"

#include <stdio.h>
#include <string.h>

static int find_entry(unsigned long inode, struct eg_conn_entry *out);
static void load_proc(const struct eg_conn_entry *e, struct eg_proc_info *pi);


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
    snprintf(j.reason, sizeof(j.reason), "%s in review by %s.",
             allow ? "Allowed" : "Blocked", who);

    struct eg_proc_info pi;
    load_proc(&e, &pi);

    if (!allow && engine_submit_block(&e.conn, &pi, j.reason) < 0)
        return EG_REVIEW_QUEUE_FULL;

    verdict_cache_store(&key, &j);
    event_judgement(&e.conn, &pi, &j);
    return EG_REVIEW_OK;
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
