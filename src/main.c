/**
 * egrixd: 아웃바운드 연결 감시 (포그라운드 + 스레드)
 * egrixd [-c 설정 파일] [-k API 키 파일] [-n] [-d]
 * -n: dry-run, 판정만 출력하고 kill, nft 미실행 (root 불필요)
 * -d: DEBUG 레벨로 출력 (설정 파일의 log_level 무시)
 * 키 파일이 없으면 LLM 없이 실행 (미판정 연결은 PENDING 출력만)
 */
#include "core/config.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/logger.h"
#include "detect/blocklist.h"
#include "detect/detector.h"
#include "detect/policy.h"
#include "detect/verdict_cache.h"
#include "llm/llm.h"
#include "respond/responder.h"
#include "scan/inode_map.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"
#include "web/web.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EG_SCAN_INTERVAL_MS 500
#define EG_DEFAULT_KEY "conf/openai.key"
#define EG_RECENT_BLOCKS 64

// 스택 크기 초과 방지
static struct eg_conn_table g_table;
static struct eg_inode_map g_imap;
static struct eg_config g_config;
static struct eg_policy g_policy;

// 직전 스캔의 아웃바운드 inode (정렬), 새 연결 판별용
static unsigned long g_seen[EG_MAX_CONNS];
static int g_n_seen;
static unsigned long g_current[EG_MAX_CONNS];
static int g_n_current;

// 최근 차단 요청한 inode, 대응 완료 전 같은 연결 중복 요청 방지
static unsigned long g_recent_blocks[EG_RECENT_BLOCKS];
static int g_recent_next;

static volatile sig_atomic_t g_stop;
static int g_dry_run;
static int g_use_llm;
static int g_web_port = -1; // 실제 대시보드 포트, 실패 시 -1

static int setup(const char *config_path, const char *key_path, int debug);
static int load_settings(const char *config_path);
static int start_threads(void);
static void shutdown_all(void);
static void on_signal(int sig);
static void scan_once(void);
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
static void print_dashboard(void);
static void interface_ips(char *buf, size_t size);
static void print_usage(void);
static void sleep_ms(int ms);


int main(int argc, char **argv)
{
    const char *config_path = EG_DEFAULT_CONFIG;
    const char *key_path = EG_DEFAULT_KEY;
    int opt;

    int debug = 0;

    while ((opt = getopt(argc, argv, "c:k:ndh")) != -1) {
        if (opt == 'c') {
            config_path = optarg;
            continue;
        }
        if (opt == 'k') {
            key_path = optarg;
            continue;
        }
        if (opt == 'n') {
            g_dry_run = 1;
            continue;
        }
        if (opt == 'd') {
            debug = 1;
            continue;
        }
        fprintf(stderr, "usage: %s [-c config] [-k keyfile] [-n] [-d]\n",
                argv[0]);
        return (opt == 'h') ? 0 : 2;
    }

    if (setup(config_path, key_path, debug) < 0)
        return 1;
    if (start_threads() < 0) {
        log_error("engine start failed");
        return 1;
    }

    log_info("egrixd started (%s, %d rule(s), block_timeout %ds, LLM %s%s)",
             g_dry_run ? "dry-run" : "enforcing", g_policy.n_rules,
             g_config.block_timeout, g_use_llm ? g_config.llm_model : "off",
             g_config.hold_pending ? ", hold_pending" : "");
    print_dashboard();

    while (!g_stop) {
        scan_once();
        sleep_ms(EG_SCAN_INTERVAL_MS);
    }

    shutdown_all();
    return 0;
}


static int setup(const char *config_path, const char *key_path, int debug)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    // nft 조기 종료 시 파이프 쓰기에 의한 SIGPIPE 종료 방지
    signal(SIGPIPE, SIG_IGN);

    if (load_settings(config_path) < 0)
        return -1;
    log_set_level(debug ? EG_LOG_DEBUG : g_config.log_level);

    g_use_llm = (llm_init(key_path, &g_config) == 0);
    if (!g_use_llm)
        log_warn("%s not readable, LLM disabled", key_path);

    if (g_dry_run)
        return 0;

    if (geteuid() != 0) {
        log_error("root required (use -n for dry-run)");
        return -1;
    }
    if (responder_init() < 0) {
        log_error("nft setup failed");
        return -1;
    }
    return 0;
}

// 설정 파일과 설정이 가리키는 정책 파일 로드
static int load_settings(const char *config_path)
{
    config_defaults(&g_config);
    if (config_load(config_path, &g_config) < 0) {
        log_error("%s: %s", config_path, strerror(errno));
        return -1;
    }

    if (policy_load(g_config.policy_file, &g_policy) < 0) {
        log_error("%s: %s", g_config.policy_file, strerror(errno));
        return -1;
    }
    return 0;
}

/**
 * 엔진, 웹 스레드 시작
 * 생성되는 스레드가 SIGINT, SIGTERM을 받지 않도록 차단 후 시작
 * 시그널은 메인 스레드에서만 처리 (nanosleep 중단으로 루프 종료)
 * 웹 서버 실패(포트 사용 중 등)는 경고 후 대시보드 없이 계속 실행
 */
static int start_threads(void)
{
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &block, &old);

    int rc = engine_start(&g_config, g_dry_run, g_use_llm);
    if (rc == 0)
        g_web_port = web_start(g_config.web_addr, (uint16_t)g_config.web_port);

    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return rc;
}

static void shutdown_all(void)
{
    web_stop();
    engine_stop();

    if (!g_dry_run)
        responder_cleanup();
    if (g_use_llm) {
        print_usage();
        llm_cleanup();
    }
    log_info("egrixd stopped");
}

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void scan_once(void)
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
    enum eg_verdict v = detect_policy(&g_policy, c, &pi, &reason);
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
    if (g_config.hold_pending)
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

/**
 * 대시보드 주소 한 줄 출력
 * 0.0.0.0이면 접속 가능한 인터페이스 주소를 함께 표시
 * 루프백이 아닌 주소는 인증 없이 노출되므로 경고 출력
 */
static void print_dashboard(void)
{
    const char *addr = g_config.web_addr;

    if (g_web_port < 0) {
        log_error("web server on %s from port %d failed, dashboard off",
                  addr, g_config.web_port);
        return;
    }

    if (strcmp(addr, "0.0.0.0") == 0) {
        char ips[256];
        interface_ips(ips, sizeof(ips));
        log_info("dashboard on port %d: %s", g_web_port, ips);
    } else {
        log_info("dashboard on http://%s:%d", addr, g_web_port);
    }

    if (strncmp(addr, "127.", 4) != 0)
        log_warn("dashboard on %s has no authentication, reachable from "
                 "the network", addr);
}

// 인터페이스별 IPv4 주소를 ", "로 이어 buf에 저장
static void interface_ips(char *buf, size_t size)
{
    snprintf(buf, size, "all interfaces");

    struct ifaddrs *list;
    if (getifaddrs(&list) < 0)
        return;

    buf[0] = '\0';
    for (struct ifaddrs *it = list; it != NULL; it = it->ifa_next) {
        if (it->ifa_addr == NULL || it->ifa_addr->sa_family != AF_INET)
            continue;

        char ip[INET_ADDRSTRLEN];
        const struct sockaddr_in *sa = (const struct sockaddr_in *)it->ifa_addr;
        inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof(ip));

        size_t used = strlen(buf);
        snprintf(buf + used, size - used, "%s%s", used ? ", " : "", ip);
    }
    freeifaddrs(list);
}

// LLM 누적 사용량과 예상 비용
static void print_usage(void)
{
    long calls, in_tokens, out_tokens;
    llm_usage(&calls, &in_tokens, &out_tokens);

    double cost = in_tokens / 1e6 * EG_PRICE_INPUT +
                  out_tokens / 1e6 * EG_PRICE_OUTPUT;
    log_info("LLM usage: %ld call(s), %ld input / %ld output tokens, "
             "about $%.4f", calls, in_tokens, out_tokens, cost);
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL); // 시그널 수신 시 조기 반환, 루프에서 g_stop 확인
}
