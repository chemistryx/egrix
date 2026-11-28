/**
 * egrixd entrypoint
 * 사용법: egrixd [-c 설정 파일] [-d] [-v] [--version]
 *   -c: 설정 파일 경로 (기본 conf/egrixd.conf)
 *   -m: monitor 모드, 판정 결과를 화면에만 출력하고 대응하지 않음 (root 불필요)
 *       kill, nft, PID 파일, 로그 파일, syslog, 백그라운드 실행 모두 미사용
 *   -v: DEBUG 레벨까지 출력 (설정 파일의 log_level 무시)
 *   --version: 버전 출력 후 종료
 * OpenAI API 키 파일(설정 api_key_file)이 없거나 읽을 수 없으면 LLM 없이 실행
 *   (리버스 셸 차단과 허용 목록만 동작, 그 외 연결은 PENDING으로 출력)
 * 시그널
 *   SIGINT, SIGTERM: 정상 종료 (nft 차단 규칙 삭제)
 *   SIGHUP: 재시작 없이 정책 파일(policy_file)을 다시 읽어 허용 목록 갱신
 *   SIGSEGV 등 fatal signal: 로그에 한 줄 기록 후 원래 동작으로 종료
 */
#include "core/config.h"
#include "core/crash.h"
#include "core/daemon.h"
#include "core/engine.h"
#include "core/logger.h"
#include "core/monitor.h"
#include "core/notify.h"
#include "core/pidfile.h"
#include "core/review.h"
#include "core/version.h"
#include "detect/policy.h"
#include "llm/llm.h"
#include "respond/incident.h"
#include "respond/responder.h"
#include "web/auth.h"
#include "web/web.h"

#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <ifaddrs.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// 스택 크기 초과 방지
static struct eg_config g_config;
static struct eg_policy g_policy;

static volatile sig_atomic_t g_stop;
static volatile sig_atomic_t g_reload; // SIGHUP 수신, 다음 스캔 전에 재적재
static volatile sig_atomic_t g_stop_signal; // 종료를 요청한 시그널 번호
static int g_monitor;
static int g_use_llm;

static int setup(const char *config_path, int verbose);
static int load_settings(const char *config_path);
static int start_daemon(void);
static int open_logs(void);
static int init_llm(const char *key_file);
static int claim_instance(void);
static int lock_instance(void);
static int start_threads(void);
static void shutdown_all(void);
static void on_signal(int sig);
static void reload(void);
static const char *signal_name(int sig);
static void print_dashboard(void);
static void interface_urls(char *buf, size_t size, int port);
static void sleep_ms(int ms);


int main(int argc, char **argv)
{
    const char *config_path = EG_DEFAULT_CONFIG;
    int verbose = 0;
    int opt;

    static const struct option long_opts[] = {
        { "version", no_argument, NULL, 'V' },
        { NULL, 0, NULL, 0 },
    };
    while ((opt = getopt_long(argc, argv, "c:mvh", long_opts, NULL)) != -1) {
        if (opt == 'c') {
            config_path = optarg;
            continue;
        }
        if (opt == 'm') {
            g_monitor = 1;
            continue;
        }
        if (opt == 'v') {
            verbose = 1;
            continue;
        }
        if (opt == 'V') {
            printf("egrixd %s\n", EG_VERSION);
            return 0;
        }
        fprintf(stderr, "usage: %s [-c config] [-m] [-v] [--version]\n",
                argv[0]);
        return (opt == 'h') ? 0 : 2;
    }

    if (setup(config_path, verbose) < 0)
        return 1;
    if (start_threads() < 0) {
        log_error("engine start failed");
        return 1;
    }

    static const char *const HOLD_NAMES[] = { "no", "review", "all" };
    log_info("egrixd %s started (%s, %d rule(s), block_timeout %ds, LLM %s, "
             "hold %s)", EG_VERSION, g_monitor ? "monitor" : "enforcing",
             g_policy.n_rules, g_config.block_timeout,
             g_use_llm ? EG_LLM_MODEL : "off", HOLD_NAMES[g_config.hold]);
    print_dashboard();
    if (g_config.daemon && !g_monitor) {
        log_info("running in background (pid %d)", (int)getpid());
        daemon_ready();
    }

    monitor_init(&g_config, &g_policy, g_use_llm);
    while (!g_stop) {
        if (g_reload) {
            g_reload = 0;
            reload();
        }
        monitor_scan();
        sleep_ms(EG_SCAN_INTERVAL_MS);
    }

    shutdown_all();
    return 0;
}


static int setup(const char *config_path, int verbose)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    // nft 조기 종료 시 파이프 쓰기에 의한 SIGPIPE 종료 방지
    signal(SIGPIPE, SIG_IGN);

    if (load_settings(config_path) < 0)
        return -1;
    log_set_level(verbose ? EG_LOG_DEBUG : g_config.log_level);

    if (!g_monitor && geteuid() != 0) {
        log_error("root required (use -m for monitor mode)");
        return -1;
    }
    if (g_config.daemon && start_daemon() < 0)
        return -1;
    if (open_logs() < 0)
        return -1;
    crash_handler_install();
    if (claim_instance() < 0)
        return -1;

    if (notify_init() < 0) {
        log_error("event notification pipe creation failed");
        return -1;
    }
    if (incident_init(g_config.incident_dir, g_monitor) < 0)
        return -1;

    g_use_llm = init_llm(g_config.api_key_file);

    if (g_monitor)
        return 0;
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
    if (g_config.web_user[0] == '\0' || g_config.web_password[0] == '\0') {
        log_error("%s: web_user and web_password are required", config_path);
        return -1;
    }

    if (policy_load(g_config.policy_file, &g_policy) < 0) {
        log_error("%s: %s", g_config.policy_file, strerror(errno));
        return -1;
    }
    return 0;
}

// 백그라운드 전환, 이후 시작 과정의 출력은 daemon_ready 전까지 터미널에 표시
static int start_daemon(void)
{
    if (g_monitor) {
        log_warn("daemon ignored in monitor mode");
        return 0;
    }
    if (daemon_begin() < 0) {
        log_error("daemon: %s", strerror(errno));
        return -1;
    }
    return 0;
}

// 키 파일을 읽어 LLM 판정 준비, 키가 없으면 0 (LLM 없이 실행)
static int init_llm(const char *key_file)
{
    if (key_file[0] == '\0') {
        log_warn("api_key_file not set, LLM disabled");
        return 0;
    }
    if (llm_init(key_file) < 0) {
        log_warn("%s not readable, LLM disabled", key_file);
        return 0;
    }
    return 1;
}

// 설정에 따라 로그 파일과 syslog 열기, monitor 모드는 화면에만 출력
static int open_logs(void)
{
    if (g_monitor)
        return 0;

    const char *log_file = g_config.log_file;
    if (log_file[0] != '\0' && log_open_file(log_file) < 0) {
        log_error("log file %s: %s", log_file, strerror(errno));
        return -1;
    }
    if (g_config.syslog)
        log_open_syslog();
    return 0;
}

/**
 * 중복 실행 확인 후 대시보드 포트 확보
 * nft 설정 전 호출 필요 (실행 중인 인스턴스의 차단 규칙 보호)
 */
static int claim_instance(void)
{
    if (!g_monitor && lock_instance() < 0)
        return -1;

    const char *addr = g_config.web_addr;
    int port = g_config.web_port;
    if (web_listen(addr, (uint16_t)port) < 0) {
        log_error("dashboard %s:%d: %s", addr, port, strerror(errno));
        return -1;
    }
    return 0;
}

// PID 파일 잠금, 이미 실행 중이면 해당 PID 출력
static int lock_instance(void)
{
    pid_t holder = 0;
    int rc = pidfile_lock(g_config.pid_file, &holder);
    if (rc == 1) {
        log_error("egrixd already running (pid %d)", (int)holder);
        return -1;
    }
    if (rc < 0) {
        log_error("pid file %s: %s", g_config.pid_file, strerror(errno));
        return -1;
    }
    return 0;
}

/**
 * 엔진, 웹 스레드 시작
 * 생성되는 스레드가 SIGINT, SIGTERM, SIGHUP을 받지 않도록 차단 후 시작
 * 시그널은 메인 스레드에서만 처리 (nanosleep 중단으로 루프 종료)
 */
static int start_threads(void)
{
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &block, &old);

    // 비밀번호는 auth로 옮긴 뒤 설정 구조체에서 삭제
    auth_init(g_config.web_user, g_config.web_password);
    explicit_bzero(g_config.web_password, sizeof(g_config.web_password));

    review_init(&g_config, g_monitor);

    int rc = incident_start(g_use_llm);
    if (rc < 0)
        log_error("incident analysis thread start failed");
    if (rc == 0)
        rc = engine_start(&g_config, g_monitor, g_use_llm);
    if (rc == 0)
        rc = web_start(g_config.web_root, g_monitor);

    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return rc;
}

static void shutdown_all(void)
{
    log_info("received %s, shutting down", signal_name(g_stop_signal));

    web_stop();
    auth_cleanup();
    int resumed = engine_stop();
    if (resumed > 0)
        log_info("resumed %d held process(es)", resumed);
    incident_cleanup();

    if (!g_monitor) {
        if (responder_cleanup() == 0)
            log_info("nft table inet egrix removed");
        else
            log_error("nft table inet egrix removal failed");
    }

    if (g_use_llm)
        llm_cleanup();
    notify_close();
    log_info("shutdown complete");
    pidfile_unlock();
    log_close_file();
    log_close_syslog();
}

static void on_signal(int sig)
{
    if (sig == SIGHUP) {
        g_reload = 1;
        return;
    }
    g_stop_signal = sig;
    g_stop = 1;
}

static const char *signal_name(int sig)
{
    if (sig == SIGINT)
        return "SIGINT";
    if (sig == SIGTERM)
        return "SIGTERM";
    return "signal";
}

/**
 * SIGHUP 처리: 정책 파일 다시 읽기
 * 정책 파일을 열 수 없으면 기존 정책 유지
 * 설정 파일(egrixd.conf) 변경은 재시작 필요
 */
static void reload(void)
{
    static struct eg_policy fresh; // 크기 문제로 스택 대신 정적 영역
    if (policy_load(g_config.policy_file, &fresh) < 0) {
        log_error("reload: %s: %s, keeping current policy",
                  g_config.policy_file, strerror(errno));
        return;
    }
    g_policy = fresh;
    log_info("policy reloaded (%d rule(s))", g_policy.n_rules);
}

/**
 * 대시보드 주소 한 줄 출력
 * 0.0.0.0이면 접속 가능한 인터페이스 주소를 함께 표시
 */
static void print_dashboard(void)
{
    const char *addr = g_config.web_addr;
    int port = g_config.web_port;

    char urls[512];
    snprintf(urls, sizeof(urls), "http://%s:%d", addr, port);
    if (strcmp(addr, "0.0.0.0") == 0)
        interface_urls(urls, sizeof(urls), port);
    log_info("dashboard listening on: %s", urls);
}

/**
 * 인터페이스별 IPv4 대시보드 주소 "http://IP:포트"를 ", "로 이어 buf에 저장
 * 목록 조회 실패 또는 IPv4 주소가 없으면 buf 유지
 */
static void interface_urls(char *buf, size_t size, int port)
{
    struct ifaddrs *list;
    if (getifaddrs(&list) < 0)
        return;

    int found = 0;
    for (struct ifaddrs *it = list; it != NULL; it = it->ifa_next) {
        if (it->ifa_addr == NULL || it->ifa_addr->sa_family != AF_INET)
            continue;

        char ip[INET_ADDRSTRLEN];
        const struct sockaddr_in *sa = (const struct sockaddr_in *)it->ifa_addr;
        inet_ntop(AF_INET, &sa->sin_addr, ip, sizeof(ip));

        // 첫 주소는 기존 내용을 덮어쓰고, 이후 주소는 이어 붙임
        size_t used = found ? strlen(buf) : 0;
        snprintf(buf + used, size - used, "%shttp://%s:%d",
                 found ? ", " : "", ip, port);
        found = 1;
    }
    freeifaddrs(list);
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL); // 시그널 수신 시 조기 반환, 루프에서 g_stop 확인
}
