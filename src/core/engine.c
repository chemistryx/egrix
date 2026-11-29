#include "core/engine.h"
#include "core/event.h"
#include "core/queue.h"
#include "core/review.h"
#include "detect/blocklist.h"
#include "llm/llm.h"
#include "respond/incident.h"
#include "respond/responder.h"
#include "scan/inode_map.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static struct eg_queue g_judge_queue;
static struct eg_queue g_block_queue;

static pthread_t g_workers[EG_LLM_WORKERS];
static int g_n_workers;
static pthread_t g_responder;

static const struct eg_config *g_cfg;
static int g_monitor;

static struct eg_inode_map g_responder_map; // 대응기 스레드 전용

// hold 설정으로 SIGSTOP한 pid, 종료 시 일괄 재개용
#define EG_MAX_HELD (EG_JUDGE_QUEUE_SIZE + EG_LLM_WORKERS + EG_REVIEW_MAX_HELD)
static pthread_mutex_t g_held_lock = PTHREAD_MUTEX_INITIALIZER;
static pid_t g_held[EG_MAX_HELD];
static int g_n_held;

static void *worker_main(void *arg);
static void *responder_main(void *arg);
static void apply_llm_verdict(const struct eg_judge_req *req,
                              struct eg_judgement *j);
static void execute_block(const struct eg_block_req *req);
static int collect_victims(unsigned long inode, pid_t *victims);
static int release_all(void);


int engine_start(const struct eg_config *cfg, int monitor, int use_llm)
{
    g_cfg = cfg;
    g_monitor = monitor;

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

int engine_stop(void)
{
    // 워커가 차단 요청을 보낼 수 있으므로 워커 종료 후 차단 큐 닫기
    llm_abort();
    queue_close(&g_judge_queue);
    for (int i = 0; i < g_n_workers; i++)
        pthread_join(g_workers[i], NULL);

    queue_close(&g_block_queue);
    pthread_join(g_responder, NULL);

    // 판정 큐에 남은 요청의 보류 프로세스까지 재개
    int resumed = release_all();

    queue_destroy(&g_judge_queue);
    queue_destroy(&g_block_queue);
    return resumed;
}

int engine_submit_judge(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const struct eg_cache_key *key)
{
    struct eg_judge_req req;
    req.conn = *c;
    req.proc = *pi;
    req.key = *key;
    req.held_pid = 0;

    // 큐 추가 후 멈추면 판정이 먼저 끝나 재개 신호를 놓칠 수 있으므로 먼저 멈춤
    if (g_cfg->hold == EG_HOLD_ALL)
        req.held_pid = engine_hold(pi->pid);

    if (queue_push(&g_judge_queue, &req) < 0) {
        engine_release(req.held_pid, 1);
        return -1;
    }
    return 0;
}

int engine_submit_block(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const struct eg_judgement *j)
{
    struct eg_block_req req;
    req.conn = *c;
    req.proc = *pi;
    req.judgement = *j;
    return queue_push(&g_block_queue, &req);
}

pid_t engine_hold(pid_t pid)
{
    if (pid <= 1 || pid == getpid())
        return 0;

    pid_t held = 0;
    pthread_mutex_lock(&g_held_lock);

    int already = 0;
    for (int i = 0; i < g_n_held; i++) {
        if (g_held[i] == pid)
            already = 1;
    }

    // 이미 보류 중이면 먼저 보류한 요청이 재개 담당
    if (!already && g_n_held < EG_MAX_HELD && kill(pid, SIGSTOP) == 0) {
        g_held[g_n_held++] = pid;
        held = pid;
    }

    pthread_mutex_unlock(&g_held_lock);
    return held;
}

void engine_release(pid_t pid, int resume)
{
    if (pid == 0)
        return;

    pthread_mutex_lock(&g_held_lock);
    for (int i = 0; i < g_n_held; i++) {
        if (g_held[i] != pid)
            continue;
        g_held[i] = g_held[--g_n_held]; // 마지막 항목으로 빈자리 채움
        if (resume)
            kill(pid, SIGCONT);
        break;
    }
    pthread_mutex_unlock(&g_held_lock);
}


static void *worker_main(void *arg)
{
    (void)arg;
    struct eg_judge_req req;

    // 큐가 닫히고 비면 종료
    while (queue_pop(&g_judge_queue, &req) == 0) {
        struct eg_judgement j;
        int rc = llm_judge(&req.conn, &req.proc, &j);
        if (rc == EG_LLM_ABORTED) {
            engine_release(req.held_pid, 1);
            continue; // 종료 중, 오류 아님
        }

        if (rc < 0) {
            // 차단 없이 통과 (fail-open), 다음 연결에서 재시도
            engine_release(req.held_pid, 1);
            verdict_cache_remove(&req.key);
            char msg[EG_REASON_LEN + 32];
            char msg_ko[EG_REASON_KO_LEN + 64];
            snprintf(msg, sizeof(msg), "LLM failed, not blocked: %s",
                     j.reason);
            snprintf(msg_ko, sizeof(msg_ko), "LLM 판정 실패, 차단하지 않음: %s",
                     j.reason_ko[0] ? j.reason_ko : j.reason);
            event_brief(EG_LOG_ERROR, "ERROR", &req.conn, &req.proc, msg,
                        msg_ko);
            continue;
        }

        apply_llm_verdict(&req, &j);

        // REVIEW는 사용자 결정까지 보류를 넘겨받음 (보류하지 않으면 재개)
        if (j.verdict == EG_VERDICT_REVIEW) {
            review_hold(&req.conn, &req.proc, &req.key, req.held_pid);
            continue;
        }

        // BLOCK이면 대응기가 멈춘 상태 그대로 kill, 그 외(monitor 모드 포함)는 재개
        int will_kill = (j.verdict == EG_VERDICT_BLOCK && !g_monitor);
        engine_release(req.held_pid, !will_kill);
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
        j->confidence < g_cfg->llm_threshold) {
        j->verdict = EG_VERDICT_REVIEW;
        j->downgraded = 1;
    }

    verdict_cache_store(&req->key, j);
    event_judgement(&req->conn, &req->proc, j);

    if (j->verdict != EG_VERDICT_BLOCK)
        return;

    blocklist_add(&req->proc, j, g_cfg->block_timeout);
    engine_submit_block(&req->conn, &req->proc, j);
}

static void *responder_main(void *arg)
{
    (void)arg;
    struct eg_block_req req;

    while (queue_pop(&g_block_queue, &req) == 0)
        execute_block(&req);
    return NULL;
}

/**
 * 소켓 보유 프로세스와 자손을 모아 kill 직전 상태를 기록한 뒤 종료, 목적지 차단
 * monitor 모드는 기록만 하고 kill, nft 생략 (프로세스를 멈추지도 않음)
 */
static void execute_block(const struct eg_block_req *req)
{
    static pid_t victims[EG_MAX_VICTIMS];
    static int killed[EG_MAX_VICTIMS];
    int n = collect_victims(req->conn.inode, victims);
    incident_snapshot(&g_responder_map, victims, n);

    struct eg_incident_response resp = {
        .monitor = g_monitor,
        .victims = n,
        .block_timeout = g_cfg->block_timeout,
    };

    if (g_monitor) {
        event_action(&req->conn, &req->proc,
                     "monitor mode, kill and nft skipped",
                     "모니터링 모드, 강제 종료와 nft 차단 생략");
    } else {
        int count = responder_kill_pids(victims, n, killed);
        resp.killed = killed;
        resp.nft_ok = responder_block_dst(&req->conn,
                                          g_cfg->block_timeout) == 0;
        char msg[128];
        char msg_ko[128];
        snprintf(msg, sizeof(msg), "killed %d process(es), %s (%ds)", count,
                 resp.nft_ok ? "nft blocked" : "nft failed",
                 g_cfg->block_timeout);
        snprintf(msg_ko, sizeof(msg_ko), "프로세스 %d개 강제 종료, %s (%d초)",
                 count, resp.nft_ok ? "nft 차단" : "nft 차단 실패",
                 g_cfg->block_timeout);
        event_action(&req->conn, &req->proc, msg, msg_ko);
    }

    incident_create(&req->conn, &req->proc, &req->judgement, &resp);
}

/**
 * 실행 시점 기준으로 소켓 보유 프로세스와 그 자손 수집
 * 요청 이후 fork한 자식까지 포함하기 위해 inode 맵 재생성
 * monitor 모드가 아니면 수집하면서 SIGSTOP (추가 fork 방지)
 * 반환값: victims에 저장한 수
 */
static int collect_victims(unsigned long inode, pid_t *victims)
{
    if (build_inode_map(&g_responder_map) < 0)
        return 0;

    pid_t holders[EG_MAX_HOLDERS];
    int n_holders = inode_map_find_all(&g_responder_map, inode, holders,
                                       EG_MAX_HOLDERS);
    int n = 0;
    for (int i = 0; i < n_holders; i++)
        n = responder_collect_tree(holders[i], !g_monitor, victims, n,
                                   EG_MAX_VICTIMS);
    return n;
}

// 보류 목록의 모든 프로세스에 SIGCONT, 재개한 수 반환
static int release_all(void)
{
    pthread_mutex_lock(&g_held_lock);
    int n = g_n_held;
    for (int i = 0; i < n; i++)
        kill(g_held[i], SIGCONT);
    g_n_held = 0;
    pthread_mutex_unlock(&g_held_lock);
    return n;
}
