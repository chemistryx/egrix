// 프로세스 트리 kill, nft 목적지 차단
#include "respond/responder.h"
#include "scan/procfs.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/**
 * 기존 테이블이 있으면 삭제 후 재생성
 * 빈 테이블 선언 후 delete 하는 nft 관용구
 */
static const char *const NFT_INIT_SCRIPT =
    "table inet egrix {}\n"
    "delete table inet egrix\n"
    "table inet egrix {\n"
    "    set blocked4 {\n"
    "        type ipv4_addr . inet_service\n"
    "        flags timeout\n"
    "    }\n"
    "    set blocked6 {\n"
    "        type ipv6_addr . inet_service\n"
    "        flags timeout\n"
    "    }\n"
    "    chain output {\n"
    "        type filter hook output priority 0; policy accept;\n"
    "        ip daddr . tcp dport @blocked4 drop\n"
    "        ip6 daddr . tcp dport @blocked6 drop\n"
    "    }\n"
    "}\n";

static const char *const NFT_CLEANUP_SCRIPT =
    "table inet egrix {}\n"
    "delete table inet egrix\n";

struct proc_pair {
    pid_t pid;
    pid_t ppid;
};

static struct proc_pair g_procs[EG_MAX_PROCS]; // 대응기 스레드 전용
static int g_n_procs;

static int run_nft(const char *script);
static int write_all(int fd, const char *buf, size_t len);
static const char *dst_to_nft(const struct eg_conn *c, char *ip, size_t len);
static void snapshot_procs(void);
static int add_children(pid_t parent, pid_t *victims, int n);


int responder_init(void)
{
    return run_nft(NFT_INIT_SCRIPT);
}

void responder_cleanup(void)
{
    run_nft(NFT_CLEANUP_SCRIPT);
}

int responder_kill_tree(pid_t pid)
{
    if (pid <= 1 || pid == getpid())
        return -1;

    // 자손 수집 중 추가 fork 방지
    if (kill(pid, SIGSTOP) < 0)
        return -1;

    snapshot_procs();

    // victims 배열 자체를 BFS 큐로 사용
    pid_t victims[EG_MAX_VICTIMS];
    int n = 0;
    victims[n++] = pid;
    for (int i = 0; i < n; i++)
        n = add_children(victims[i], victims, n);

    int killed = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (kill(victims[i], SIGKILL) == 0)
            killed++;
    }
    return killed;
}

int responder_block_dst(const struct eg_conn *c, int timeout)
{
    char ip[INET6_ADDRSTRLEN];
    const char *set = dst_to_nft(c, ip, sizeof(ip));

    char script[256];
    snprintf(script, sizeof(script),
             "add element inet egrix %s { %s . %u timeout %ds }\n",
             set, ip, (unsigned)c->rport, timeout);
    return run_nft(script);
}


/**
 * nft -f - 실행 후 script를 stdin으로 전달
 * 셸을 거치지 않으므로 인자 주입 없음
 */
static int run_nft(const char *script)
{
    int fds[2];
    if (pipe(fds) < 0)
        return -1;

    pid_t child = fork();
    if (child < 0) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }

    if (child == 0) {
        dup2(fds[0], STDIN_FILENO);
        close(fds[0]);
        close(fds[1]);
        execlp("nft", "nft", "-f", "-", (char *)NULL);
        _exit(127); // exec 실패
    }

    close(fds[0]);
    int write_ok = write_all(fds[1], script, strlen(script));
    close(fds[1]); // nft에 EOF 전달

    int status;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }

    if (write_ok < 0)
        return -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return -1;
    return 0;
}

static int write_all(int fd, const char *buf, size_t len)
{
    size_t done = 0;

    while (done < len) {
        ssize_t n = write(fd, buf + done, len - done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

// 목적지 IP 문자열을 ip에 저장, 넣을 set 이름 반환
static const char *dst_to_nft(const struct eg_conn *c, char *ip, size_t len)
{
    if (c->family == AF_INET) {
        inet_ntop(AF_INET, &c->raddr.v4, ip, len);
        return "blocked4";
    }

    // IPv4 매핑 주소는 IPv4 패킷으로 전송되므로 blocked4
    if (IN6_IS_ADDR_V4MAPPED(&c->raddr.v6)) {
        struct in_addr v4;
        memcpy(&v4, &c->raddr.v6.s6_addr[12], sizeof(v4));
        inet_ntop(AF_INET, &v4, ip, len);
        return "blocked4";
    }

    inet_ntop(AF_INET6, &c->raddr.v6, ip, len);
    return "blocked6";
}

// 전체 프로세스의 (pid, ppid) 목록 수집
static void snapshot_procs(void)
{
    g_n_procs = 0;

    DIR *proc = opendir("/proc");
    if (proc == NULL)
        return;

    struct dirent *de;
    while ((de = readdir(proc)) != NULL && g_n_procs < EG_MAX_PROCS) {
        if (!procfs_is_number(de->d_name))
            continue;

        pid_t pid = (pid_t)strtol(de->d_name, NULL, 10);
        pid_t ppid;
        if (procfs_read_status(pid, NULL, 0, &ppid, NULL) < 0)
            continue;

        g_procs[g_n_procs].pid = pid;
        g_procs[g_n_procs].ppid = ppid;
        g_n_procs++;
    }
    closedir(proc);
}

// parent의 자식을 SIGSTOP 후 victims에 추가, 새 개수 반환
static int add_children(pid_t parent, pid_t *victims, int n)
{
    for (int i = 0; i < g_n_procs && n < EG_MAX_VICTIMS; i++) {
        if (g_procs[i].ppid != parent)
            continue;

        kill(g_procs[i].pid, SIGSTOP);
        victims[n++] = g_procs[i].pid;
    }
    return n;
}
