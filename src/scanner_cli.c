/**
 * 스캐너 테스트용 CLI (egrix-scan)
 * egrix-scan: 아웃바운드 연결과 프로세스 정보 출력
 * egrix-scan -a: ESTABLISHED 전체 출력 (ss 비교용)
 * 다른 사용자 프로세스 조회 시 root 권한 필요
 */
#include "inode_map.h"
#include "proc_info.h"
#include "tcp_table.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct eg_conn_table g_table; // 스택 크기 초과 방지
static struct eg_inode_map g_imap;

static int scan(void);
static void print_listen_ports(void);
static void print_conn(const struct eg_conn *c, int outbound);
static void print_proc(pid_t pid, unsigned long conn_inode);
static void print_chain(const struct eg_proc_info *pi);
static void print_stdio_flags(const struct eg_proc_info *pi,
                              unsigned long conn_inode);


int main(int argc, char **argv)
{
    int show_all = 0;
    int opt;

    while ((opt = getopt(argc, argv, "ah")) != -1) {
        if (opt == 'a') {
            show_all = 1;
            continue;
        }
        fprintf(stderr, "usage: %s [-a]\n", argv[0]);
        return (opt == 'h') ? 0 : 2;
    }

    if (scan() < 0)
        return 1;

    if (geteuid() != 0)
        fprintf(stderr, "note: not root, other users' processes "
                        "shown as pid=?\n");

    print_listen_ports();

    int shown = 0;
    for (int i = 0; i < g_table.n_conns; i++) {
        const struct eg_conn *c = &g_table.conns[i];
        int outbound = is_outbound(&g_table, c);
        if (!show_all && !outbound)
            continue;

        print_conn(c, outbound);
        shown++;
    }

    printf("\n%d connection(s)", shown);
    if (g_table.truncated)
        printf(" [conn table truncated]");
    if (g_imap.truncated)
        printf(" [inode map truncated]");
    printf("\n");
    return 0;
}


// TCP 테이블과 inode 맵 수집
static int scan(void)
{
    eg_conn_table_reset(&g_table);
    if (parse_tcp_table("/proc/net/tcp", &g_table) < 0) {
        perror("/proc/net/tcp");
        return -1;
    }
    if (parse_tcp_table("/proc/net/tcp6", &g_table) < 0)
        perror("/proc/net/tcp6"); // IPv6 비활성 시 무시

    if (build_inode_map(&g_imap) < 0) {
        perror("/proc");
        return -1;
    }
    return 0;
}

static void print_listen_ports(void)
{
    printf("listen ports (%d):", g_table.n_listen);
    for (int i = 0; i < g_table.n_listen; i++)
        printf(" %u", g_table.listen_ports[i]);
    printf("\n\n");
}

static void print_conn(const struct eg_conn *c, int outbound)
{
    char local[INET6_ADDRSTRLEN + 8];
    char remote[INET6_ADDRSTRLEN + 8];
    eg_fmt_endpoint(c->family, &c->laddr, c->lport, local, sizeof(local));
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));

    const char *proto = (c->family == AF_INET6) ? "tcp6" : "tcp";
    const char *dir = outbound ? "OUT" : "IN";
    printf("%-4s %-3s %s -> %s uid=%u inode=%lu ",
           proto, dir, local, remote, (unsigned)c->uid, c->inode);

    pid_t pid = inode_map_find(&g_imap, c->inode);
    if (pid < 0) {
        printf("pid=?\n");
        return;
    }
    printf("pid=%d\n", (int)pid);
    print_proc(pid, c->inode);
}

static void print_proc(pid_t pid, unsigned long conn_inode)
{
    struct eg_proc_info pi;
    if (get_proc_info(pid, &pi) < 0) {
        printf("    (pid %d: process exited)\n", (int)pid);
        return;
    }

    const char *exe = pi.exe[0] ? pi.exe : "(permission denied)";
    const char *cwd = pi.cwd[0] ? pi.cwd : "(permission denied)";

    printf("    pid=%d ppid=%d user=%s comm=%s\n",
           (int)pi.pid, (int)pi.ppid, pi.user, pi.comm);
    printf("    exe=%s%s\n", exe, pi.exe_deleted ? " [DELETED]" : "");
    printf("    cmdline=%s\n", pi.cmdline);
    printf("    cwd=%s\n", cwd);
    print_chain(&pi);
    print_stdio_flags(&pi, conn_inode);
}

static void print_chain(const struct eg_proc_info *pi)
{
    printf("    chain=");
    if (pi->chain_len == 0) {
        printf("-\n");
        return;
    }

    for (int i = 0; i < pi->chain_len; i++) {
        if (i > 0)
            printf(" <- ");
        printf("%s", pi->chain[i]);
    }
    printf("\n");
}

// stdio 소켓 관련 신호, 해당 없으면 출력 생략
static void print_stdio_flags(const struct eg_proc_info *pi,
                              unsigned long conn_inode)
{
    int shell = is_shell_on_socket(pi->pid);
    if (!pi->stdio_is_socket && shell != 1)
        return;

    // stdio 소켓과 해당 TCP 연결의 일치 여부 확인 (유닉스 소켓쌍 제외)
    int fd0_on_conn = (pi->stdio_inode[0] == conn_inode);
    int fd1_on_conn = (pi->stdio_inode[1] == conn_inode);
    int stdio_on_conn = (fd0_on_conn && fd1_on_conn);
    int reverse_shell = (shell == 1 && stdio_on_conn);

    printf("    !! stdio_is_socket=%d shell_on_socket=%d"
           " stdio_on_this_conn=%d%s\n",
           pi->stdio_is_socket, shell, stdio_on_conn,
           reverse_shell ? "  => REVERSE SHELL" : "");
}
