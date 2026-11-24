/**
 * egrixd: 아웃바운드 연결 감시 (2단계, 포그라운드 루프)
 * egrixd [-c 정책 파일] [-n]
 * -n: dry-run, 판정만 출력하고 kill, nft 미실행 (root 불필요)
 */
#include "detector.h"
#include "inode_map.h"
#include "policy.h"
#include "proc_info.h"
#include "responder.h"
#include "tcp_table.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EG_SCAN_INTERVAL_MS 500
#define EG_DEFAULT_POLICY "conf/policy.conf"

// 스택 크기 초과 방지
static struct eg_conn_table g_table;
static struct eg_inode_map g_imap;
static struct eg_policy g_policy;

// 직전 스캔의 아웃바운드 inode (정렬), 새 연결 판별용
static unsigned long g_seen[EG_MAX_CONNS];
static int g_n_seen;
static unsigned long g_current[EG_MAX_CONNS];
static int g_n_current;

static volatile sig_atomic_t g_stop;
static int g_dry_run;

static int setup(const char *policy_path);
static void on_signal(int sig);
static void scan_once(void);
static void handle_conn(const struct eg_conn *c);
static void block_reverse_shell(const struct eg_conn *c, pid_t shell_pid);
static int is_seen(unsigned long inode);
static void remember_current(void);
static int cmp_ulong(const void *a, const void *b);
static void print_event(const char *tag, const struct eg_conn *c,
                        const struct eg_proc_info *pi, const char *reason);
static void sleep_ms(int ms);


int main(int argc, char **argv)
{
    const char *policy_path = EG_DEFAULT_POLICY;
    int opt;

    while ((opt = getopt(argc, argv, "c:nh")) != -1) {
        if (opt == 'c') {
            policy_path = optarg;
            continue;
        }
        if (opt == 'n') {
            g_dry_run = 1;
            continue;
        }
        fprintf(stderr, "usage: %s [-c policy] [-n]\n", argv[0]);
        return (opt == 'h') ? 0 : 2;
    }

    if (setup(policy_path) < 0)
        return 1;

    printf("egrixd started (%s, %d rule(s), block_timeout %ds)\n",
           g_dry_run ? "dry-run" : "enforcing",
           g_policy.n_rules, g_policy.block_timeout);
    fflush(stdout);

    while (!g_stop) {
        scan_once();
        sleep_ms(EG_SCAN_INTERVAL_MS);
    }

    if (!g_dry_run)
        responder_cleanup();
    printf("egrixd stopped\n");
    return 0;
}


static int setup(const char *policy_path)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    // nft 조기 종료 시 파이프 쓰기에 의한 SIGPIPE 종료 방지
    signal(SIGPIPE, SIG_IGN);

    if (policy_load(policy_path, &g_policy) < 0) {
        perror(policy_path);
        return -1;
    }

    if (g_dry_run)
        return 0;

    if (geteuid() != 0) {
        fprintf(stderr, "egrixd: root required (use -n for dry-run)\n");
        return -1;
    }
    if (responder_init() < 0) {
        fprintf(stderr, "egrixd: nft setup failed\n");
        return -1;
    }
    return 0;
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
    fflush(stdout);
}

static void handle_conn(const struct eg_conn *c)
{
    int seen = is_seen(c->inode);

    // dry-run은 kill하지 않으므로 같은 연결 반복 출력 방지
    if (g_dry_run && seen)
        return;

    // 연결 이후 셸이 소켓을 넘겨받는 경우 대비, 강한 신호는 매 스캔 검사
    pid_t shell_pid = detect_reverse_shell(&g_imap, c);
    if (shell_pid > 0) {
        block_reverse_shell(c, shell_pid);
        return;
    }

    if (seen)
        return;

    pid_t pid = inode_map_find(&g_imap, c->inode);
    if (pid < 0)
        return; // 권한 부족 또는 이미 종료

    struct eg_proc_info pi;
    if (get_proc_info(pid, &pi) < 0)
        return;

    const char *reason;
    enum eg_verdict v = detect_policy(&g_policy, c, &pi, &reason);
    print_event(eg_verdict_str(v), c, &pi, reason);
}

static void block_reverse_shell(const struct eg_conn *c, pid_t shell_pid)
{
    struct eg_proc_info pi;
    if (get_proc_info(shell_pid, &pi) < 0)
        return;

    print_event("BLOCK", c, &pi, "reverse shell");
    if (g_dry_run)
        return;

    // 소켓을 보유한 모든 프로세스와 그 자손 종료
    pid_t holders[EG_MAX_HOLDERS];
    int n = inode_map_find_all(&g_imap, c->inode, holders, EG_MAX_HOLDERS);
    int killed = 0;
    for (int i = 0; i < n; i++) {
        int k = responder_kill_tree(holders[i]);
        if (k > 0)
            killed += k;
    }
    printf("    killed %d process(es)\n", killed);

    if (responder_block_dst(c, g_policy.block_timeout) < 0)
        printf("    nft: block failed\n");
    else
        printf("    nft: destination blocked for %ds\n",
               g_policy.block_timeout);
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

static void print_event(const char *tag, const struct eg_conn *c,
                        const struct eg_proc_info *pi, const char *reason)
{
    char ts[16];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(ts, sizeof(ts), "%H:%M:%S", &tm);

    char local[INET6_ADDRSTRLEN + 8];
    char remote[INET6_ADDRSTRLEN + 8];
    eg_fmt_endpoint(c->family, &c->laddr, c->lport, local, sizeof(local));
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));

    printf("%s [%s] %s -> %s pid=%d user=%s exe=%s: %s\n",
           ts, tag, local, remote, (int)pi->pid, pi->user,
           pi->exe[0] ? pi->exe : pi->comm, reason);
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL); // 시그널 수신 시 조기 반환, 루프에서 g_stop 확인
}
