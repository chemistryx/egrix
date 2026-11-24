#include "core/monitor.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/logger.h"
#include "detect/blocklist.h"
#include "detect/detector.h"
#include "detect/verdict_cache.h"
#include "scan/inode_map.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define EG_RECENT_BLOCKS 64

static const struct eg_config *g_cfg;
static const struct eg_policy *g_policy;
static int g_use_llm;

// 스택 크기 초과 방지
static struct eg_conn_table g_table;
static struct eg_inode_map g_imap;

// 직전 스캔의 아웃바운드 inode (정렬), 새 연결 판별용
static unsigned long g_seen[EG_MAX_CONNS];
static int g_n_seen;
static unsigned long g_current[EG_MAX_CONNS];
static int g_n_current;

// 최근 차단 요청한 inode, 대응 완료 전 같은 연결 중복 요청 방지
static unsigned long g_recent_blocks[EG_RECENT_BLOCKS];
static int g_recent_next;

static void handle_conn(const struct eg_conn *c);
static void block_reverse_shell(const struct eg_conn *c, pid_t shell_pid);
static void judge_with_llm(const struct eg_conn *c,
                           const struct eg_proc_info *pi);
static void apply_cached(const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         struct eg_judgement *hit);
static int block_requested(unsigned long inode);
static int is_seen(unsigned long inode);
static void remember_current(void);
static int cmp_ulong(const void *a, const void *b);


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

    g_n_current = 0;
    for (int i = 0; i < g_table.n_conns; i++) {
        const struct eg_conn *c = &g_table.conns[i];
        if (!is_outbound(&g_table, c))
            continue;

        handle_conn(c);
        g_current[g_n_current++] = c->inode;
    }
    remember_current();
}


static void handle_conn(const struct eg_conn *c)
{
    // 연결 이후 셸이 소켓을 넘겨받는 경우 대비, 강한 신호는 매 스캔 검사
    pid_t shell_pid = detect_reverse_shell(&g_imap, c);
    if (shell_pid > 0) {
        block_reverse_shell(c, shell_pid);
        return;
    }

    if (is_seen(c->inode))
        return;

    pid_t pid = inode_map_find(&g_imap, c->inode);
    if (pid < 0)
        return; // 권한 부족 또는 이미 종료
    if (pid == getpid())
        return; // egrixd 자신의 LLM API 연결

    struct eg_proc_info pi;
    if (get_proc_info(pid, &pi) < 0)
        return;

    const char *reason;
    enum eg_verdict v = detect_policy(g_policy, c, &pi, &reason);
    if (v != EG_VERDICT_PENDING) {
        event_brief(EG_LOG_DEBUG, eg_verdict_str(v), c, &pi, reason);
        return;
    }
    judge_with_llm(c, &pi);
}

static void block_reverse_shell(const struct eg_conn *c, pid_t shell_pid)
{
    if (block_requested(c->inode))
        return;

    struct eg_proc_info pi;
    if (get_proc_info(shell_pid, &pi) < 0)
        return;

    struct eg_judgement j;
    memset(&j, 0, sizeof(j));
    j.verdict = EG_VERDICT_BLOCK;
    j.confidence = 1.0;
    snprintf(j.source, sizeof(j.source), "rule");
    snprintf(j.category, sizeof(j.category), "reverse_shell");
    snprintf(j.signals, sizeof(j.signals),
             "shell process, stdin/stdout bound to this TCP connection");
    snprintf(j.reason, sizeof(j.reason),
             "Interactive shell I/O is redirected to a remote host.");

    event_judgement(c, &pi, &j);
    if (engine_submit_block(c, &pi, j.reason) < 0)
        event_brief(EG_LOG_ERROR, "ERROR", c, &pi,
                    "block queue full, request dropped");
}

/**
 * 차단 목록 적중 시 즉시 차단, 캐시 적중 시 저장된 판정 적용,
 * 둘 다 아니면 LLM 판정 큐에 추가
 * 같은 키가 판정 중이면 대기 (PENDING 예약으로 중복 호출 방지)
 */
static void judge_with_llm(const struct eg_conn *c,
                           const struct eg_proc_info *pi)
{
    struct eg_judgement blocked;
    if (blocklist_match(pi, &blocked) == 0) {
        // 이전에 차단한 프로그램의 다른 목적지 접속
        snprintf(blocked.source, sizeof(blocked.source), "blocklist");
        event_judgement(c, pi, &blocked);
        engine_submit_block(c, pi, blocked.reason);
        return;
    }

    struct eg_cache_key key;
    cache_key_make(&key, c, pi->exe);

    struct eg_judgement hit;
    if (verdict_cache_lookup(&key, &hit) == 0) {
        apply_cached(c, pi, &hit);
        return;
    }

    if (!g_use_llm) {
        event_brief(EG_LOG_INFO, "PENDING", c, pi,
                    "no matching rule, LLM disabled");
        return;
    }
    if (!verdict_cache_reserve(&key))
        return; // 다른 스레드가 방금 같은 키 예약

    if (engine_submit_judge(c, pi, &key) < 0) {
        verdict_cache_remove(&key);
        event_brief(EG_LOG_WARN, "PENDING", c, pi, "judge queue full, skipped");
        return;
    }

    const char *msg = "no matching rule, sent to LLM";
    if (g_cfg->hold_pending)
        msg = "no matching rule, sent to LLM, process held";
    event_brief(EG_LOG_INFO, "PENDING", c, pi, msg);
}

// 저장된 판정 출력, BLOCK이면 이번 연결도 차단 요청
static void apply_cached(const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         struct eg_judgement *hit)
{
    if (hit->verdict == EG_VERDICT_PENDING)
        return; // 같은 키 판정 진행 중

    snprintf(hit->source, sizeof(hit->source), "LLM(cached)");
    event_judgement(c, pi, hit);

    if (hit->verdict == EG_VERDICT_BLOCK)
        engine_submit_block(c, pi, hit->reason);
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

static int is_seen(unsigned long inode)
{
    unsigned long *hit = bsearch(&inode, g_seen, (size_t)g_n_seen,
                                 sizeof(g_seen[0]), cmp_ulong);
    return hit != NULL;
}

// 이번 스캔 목록을 다음 스캔의 비교 기준으로 저장
static void remember_current(void)
{
    qsort(g_current, (size_t)g_n_current, sizeof(g_current[0]), cmp_ulong);
    memcpy(g_seen, g_current, sizeof(g_current[0]) * (size_t)g_n_current);
    g_n_seen = g_n_current;
}

static int cmp_ulong(const void *a, const void *b)
{
    unsigned long x = *(const unsigned long *)a;
    unsigned long y = *(const unsigned long *)b;

    if (x < y)
        return -1;
    if (x > y)
        return 1;
    return 0;
}
