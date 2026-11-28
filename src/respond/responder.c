#include "respond/responder.h"
#include "core/logger.h"
#include "scan/procfs.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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
static void exec_nft(int in_fd, int out_fd);
static void read_output(int fd, char *buf, size_t size);
static void report_nft(int status, char *output);
static int make_pipe(int fds[2]);
static int write_all(int fd, const char *buf, size_t len);
static const char *dst_to_nft(const struct eg_conn *c, char *ip, size_t len);
static void snapshot_procs(void);
static int add_children(pid_t parent, int freeze, pid_t *victims, int n,
                        int max);
static int contains(const pid_t *pids, int n, pid_t pid);


int responder_init(void)
{
    return run_nft(NFT_INIT_SCRIPT);
}

int responder_cleanup(void)
{
    return run_nft(NFT_CLEANUP_SCRIPT);
}

int responder_collect_tree(pid_t pid, int freeze, pid_t *victims, int n,
                           int max)
{
    if (pid <= 1 || pid == getpid() || n >= max || contains(victims, n, pid))
        return n;
    if (freeze && kill(pid, SIGSTOP) < 0)
        return n;

    snapshot_procs();

    // victims 배열 자체를 BFS 큐로 사용
    int start = n;
    victims[n++] = pid;
    for (int i = start; i < n; i++)
        n = add_children(victims[i], freeze, victims, n, max);
    return n;
}

int responder_kill_pids(const pid_t *victims, int n, int *killed)
{
    int count = 0;
    for (int i = n - 1; i >= 0; i--) {
        killed[i] = kill(victims[i], SIGKILL) == 0;
        count += killed[i];
    }
    return count;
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
 * nft의 stdout, stderr는 pipe로 받아 종료 후 로그로 기록
 */
static int run_nft(const char *script)
{
    int in[2], out[2];
    if (make_pipe(in) < 0)
        return -1;
    if (make_pipe(out) < 0) {
        close(in[0]);
        close(in[1]);
        return -1;
    }

    pid_t child = fork();
    if (child == 0)
        exec_nft(in[0], out[1]); // 반환하지 않음

    close(in[0]);
    close(out[1]);
    if (child < 0) {
        close(in[1]);
        close(out[0]);
        return -1;
    }

    int write_ok = write_all(in[1], script, strlen(script));
    close(in[1]); // nft에 EOF 전달

    // nft는 입력을 끝까지 읽은 뒤 출력하므로 쓰기 완료 후 읽어도 대기 없음
    char output[2048];
    read_output(out[0], output, sizeof(output));
    close(out[0]);

    int status;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }

    report_nft(status, output);
    if (write_ok < 0)
        return -1;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return -1;
    return 0;
}

// 자식: pipe를 stdin과 stdout, stderr에 연결하고 nft 실행
static void exec_nft(int in_fd, int out_fd)
{
    dup2(in_fd, STDIN_FILENO);
    dup2(out_fd, STDOUT_FILENO);
    dup2(out_fd, STDERR_FILENO);
    execlp("nft", "nft", "-f", "-", (char *)NULL);
    _exit(127); // exec 실패
}

// EOF까지 읽어 buf에 저장 ('\0' 종료), buf를 넘치는 부분은 버림
static void read_output(int fd, char *buf, size_t size)
{
    size_t len = 0;
    char chunk[256];

    for (;;) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;

        size_t keep = size - 1 - len;
        if ((size_t)n < keep)
            keep = (size_t)n;
        memcpy(buf + len, chunk, keep);
        len += keep;
    }
    buf[len] = '\0';
}

/**
 * nft 출력을 줄 단위로 로그 기록, 실패면 ERROR, 성공인데 출력이 있으면 WARN
 * exec 실패(종료 코드 127)는 nft 미설치로 안내
 */
static void report_nft(int status, char *output)
{
    int failed = !WIFEXITED(status) || WEXITSTATUS(status) != 0;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127 && output[0] == '\0') {
        log_error("nft not found (nftables package required)");
        return;
    }

    char *save;
    char *line = strtok_r(output, "\n", &save);
    while (line != NULL) {
        if (failed)
            log_error("nft: %s", line);
        else
            log_warn("nft: %s", line);
        line = strtok_r(NULL, "\n", &save);
    }
}

// 양쪽 FD_CLOEXEC pipe (자식은 dup2로 받은 fd만 유지)
static int make_pipe(int fds[2])
{
    if (pipe(fds) < 0)
        return -1;
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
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

// parent의 자식을 victims에 추가 (freeze면 SIGSTOP), 새 개수 반환
static int add_children(pid_t parent, int freeze, pid_t *victims, int n,
                        int max)
{
    for (int i = 0; i < g_n_procs && n < max; i++) {
        if (g_procs[i].ppid != parent || contains(victims, n, g_procs[i].pid))
            continue;

        if (freeze)
            kill(g_procs[i].pid, SIGSTOP);
        victims[n++] = g_procs[i].pid;
    }
    return n;
}

static int contains(const pid_t *pids, int n, pid_t pid)
{
    for (int i = 0; i < n; i++) {
        if (pids[i] == pid)
            return 1;
    }
    return 0;
}
