// 판정 엔진 스레드 (LLM 워커, 대응기)
#include "engine.h"
#include "blocklist.h"
#include "event.h"
#include "inode_map.h"
#include "llm.h"
#include "queue.h"
#include "responder.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static struct eg_queue g_judge_queue;
static struct eg_queue g_block_queue;

static pthread_t g_workers[EG_LLM_WORKERS];
static int g_n_workers;
static pthread_t g_responder;

static const struct eg_policy *g_policy;
static int g_dry_run;

static struct eg_inode_map g_responder_map; // 대응기 스레드 전용

static void *worker_main(void *arg);
static void *responder_main(void *arg);
static void apply_llm_verdict(const struct eg_judge_req *req,
                              struct eg_judgement *j);
static void execute_block(const struct eg_block_req *req);
static int kill_holders(unsigned long inode);


int engine_start(const struct eg_policy *policy, int dry_run, int use_llm)
{
    g_policy = policy;
    g_dry_run = dry_run;

    if (queue_init(&g_judge_queue, sizeof(struct eg_judge_req),
                   EG_JUDGE_QUEUE_SIZE) < 0)
        return -1;
    if (queue_init(&g_block_queue, sizeof(struct eg_block_req),
                   EG_BLOCK_QUEUE_SIZE) < 0)
        return -1;

    if (pthread_create(&g_responder, NULL, responder_main, NULL) != 0)
        return -1;

    g_n_workers = 0;
    if (!use_llm)
        return 0;

    for (int i = 0; i < EG_LLM_WORKERS; i++) {
        if (pthread_create(&g_workers[i], NULL, worker_main, NULL) != 0)
            return -1;
        g_n_workers++;
    }
    return 0;
}

void engine_stop(void)
{
    // 워커가 차단 요청을 보낼 수 있으므로 워커 종료 후 차단 큐 닫기
    llm_abort();
    queue_close(&g_judge_queue);
    for (int i = 0; i < g_n_workers; i++)
        pthread_join(g_workers[i], NULL);

    queue_close(&g_block_queue);
    pthread_join(g_responder, NULL);

    queue_destroy(&g_judge_queue);
    queue_destroy(&g_block_queue);
}

int engine_submit_judge(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const struct eg_cache_key *key)
{
    struct eg_judge_req req;
    req.conn = *c;
    req.proc = *pi;
    req.key = *key;
    return queue_push(&g_judge_queue, &req);
}

int engine_submit_block(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const char *reason)
{
    struct eg_block_req req;
    req.conn = *c;
    req.proc = *pi;
    snprintf(req.reason, sizeof(req.reason), "%s", reason);
    return queue_push(&g_block_queue, &req);
}


static void *worker_main(void *arg)
{
    (void)arg;
    struct eg_judge_req req;

    // 큐가 닫히고 비면 종료
    while (queue_pop(&g_judge_queue, &req) == 0) {
        struct eg_judgement j;
        int rc = llm_judge(&req.conn, &req.proc, &j);
        if (rc == EG_LLM_ABORTED)
            continue; // 종료 중, 오류 아님

        if (rc < 0) {
            // 차단 없이 통과 (fail-open), 다음 연결에서 재시도
            verdict_cache_remove(&req.key);
            char msg[EG_REASON_LEN + 32];
            snprintf(msg, sizeof(msg), "LLM failed, not blocked: %s",
                     j.reason);
            event_brief("ERROR", &req.conn, &req.proc, msg);
            continue;
        }
        apply_llm_verdict(&req, &j);
    }
    return NULL;
}

/**
 * confidence가 임계값 미만인 block은 REVIEW로 강등
 * 결과를 캐시에 저장하고 block이면 차단 목록 등록 후 차단 요청
 */
static void apply_llm_verdict(const struct eg_judge_req *req,
                              struct eg_judgement *j)
{
    if (j->verdict == EG_VERDICT_BLOCK &&
        j->confidence < g_policy->llm_threshold) {
        j->verdict = EG_VERDICT_REVIEW;
        j->downgraded = 1;
    }

    verdict_cache_store(&req->key, j);
    event_judgement(&req->conn, &req->proc, j);

    if (j->verdict != EG_VERDICT_BLOCK)
        return;

    blocklist_add(&req->proc, j, g_policy->block_timeout);
    engine_submit_block(&req->conn, &req->proc, j->reason);
}

static void *responder_main(void *arg)
{
    (void)arg;
    struct eg_block_req req;

    while (queue_pop(&g_block_queue, &req) == 0)
        execute_block(&req);
    return NULL;
}

static void execute_block(const struct eg_block_req *req)
{
    if (g_dry_run) {
        event_action(&req->conn, &req->proc, "dry-run, kill and nft skipped");
        return;
    }

    int killed = kill_holders(req->conn.inode);

    const char *nft = "nft blocked";
    if (responder_block_dst(&req->conn, g_policy->block_timeout) < 0)
        nft = "nft failed";

    event_action(&req->conn, &req->proc, "killed %d process(es), %s (%ds)",
                 killed, nft, g_policy->block_timeout);
}

/**
 * 실행 시점 기준으로 소켓 보유 프로세스를 다시 찾아 종료
 * 요청 이후 fork한 자식까지 포함하기 위해 inode 맵 재생성
 */
static int kill_holders(unsigned long inode)
{
    if (build_inode_map(&g_responder_map) < 0)
        return 0;

    pid_t holders[EG_MAX_HOLDERS];
    int n = inode_map_find_all(&g_responder_map, inode, holders,
                               EG_MAX_HOLDERS);
    int killed = 0;

    for (int i = 0; i < n; i++) {
        int k = responder_kill_tree(holders[i]);
        if (k > 0)
            killed += k;
    }
    return killed;
}
