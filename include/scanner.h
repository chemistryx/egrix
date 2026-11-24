/**
 * /proc 기반 TCP 연결 수집과 프로세스 정보 조회
 * 반환값: 성공 0, 실패 -1
 * eg_conn_table, eg_inode_map은 크기 문제로 static 또는 malloc 할당 필요
 */
#ifndef EGRIX_SCANNER_H
#define EGRIX_SCANNER_H

#include <limits.h>
#include <netinet/in.h>
#include <stdint.h>
#include <sys/types.h>

#define EG_MAX_CONNS 4096
#define EG_MAX_LISTEN 1024
#define EG_MAX_INODES 16384
#define EG_MAX_CHAIN 8
#define EG_COMM_LEN 16 // 커널 TASK_COMM_LEN
#define EG_USER_LEN 32
#define EG_CMDLINE_LEN 1024

// /proc/net/tcp st 값, <netinet/tcp.h> TCP_* 충돌 방지용 EG_ 접두사
enum eg_tcp_state {
    EG_TCP_ESTABLISHED = 0x01,
    EG_TCP_SYN_SENT = 0x02,
    EG_TCP_SYN_RECV = 0x03,
    EG_TCP_FIN_WAIT1 = 0x04,
    EG_TCP_FIN_WAIT2 = 0x05,
    EG_TCP_TIME_WAIT = 0x06,
    EG_TCP_CLOSE = 0x07,
    EG_TCP_CLOSE_WAIT = 0x08,
    EG_TCP_LAST_ACK = 0x09,
    EG_TCP_LISTEN = 0x0A,
    EG_TCP_CLOSING = 0x0B,
};

union eg_addr {
    struct in_addr v4;
    struct in6_addr v6;
};

struct eg_conn {
    int family; // AF_INET, AF_INET6
    union eg_addr laddr;
    union eg_addr raddr;
    uint16_t lport; // 호스트 바이트 순서
    uint16_t rport;
    int state; // enum eg_tcp_state
    uid_t uid;
    unsigned long inode;
};

/**
 * conns: ESTABLISHED 연결만 저장
 * listen_ports: v4/v6 통합 LISTEN 로컬 포트 목록
 */
struct eg_conn_table {
    struct eg_conn conns[EG_MAX_CONNS];
    int n_conns;
    uint16_t listen_ports[EG_MAX_LISTEN];
    int n_listen;
    int truncated; // 용량 초과 시 1
};

struct eg_inode_entry {
    unsigned long inode;
    pid_t pid;
};

// (inode, pid) 오름차순 정렬 상태
struct eg_inode_map {
    struct eg_inode_entry entries[EG_MAX_INODES];
    int n;
    int truncated;
};

struct eg_proc_info {
    pid_t pid;
    pid_t ppid;
    uid_t uid;
    char user[EG_USER_LEN];
    char comm[EG_COMM_LEN];
    char exe[PATH_MAX]; // " (deleted)" 제거 경로, 읽기 실패 시 ""
    int exe_deleted;
    char cmdline[EG_CMDLINE_LEN]; // '\0' -> ' '
    char cwd[PATH_MAX];
    char chain[EG_MAX_CHAIN][EG_COMM_LEN]; // chain[0]: 부모 comm, PID 1 제외
    int chain_len;
    int stdio_is_socket; // fd 0, 1 모두 소켓이면 1 (유닉스 소켓 포함)
    // fd 0, 1 소켓 inode (아니면 0), 유닉스 소켓쌍 오탐 제거용
    unsigned long stdio_inode[2];
};

// tcp_table.c

/**
 * /proc/net/tcp 또는 /proc/net/tcp6 파싱 결과를 out에 추가
 * 최초 사용 전 eg_conn_table_reset 호출 필요
 */
void eg_conn_table_reset(struct eg_conn_table *t);
int parse_tcp_table(const char *path, struct eg_conn_table *out);

// ESTABLISHED이고 로컬 포트가 LISTEN 목록에 없으면 1
int is_outbound(const struct eg_conn_table *table, const struct eg_conn *c);

/**
 * "1.2.3.4:80" 또는 "[::1]:80" 형식 문자열
 * buf 크기는 INET6_ADDRSTRLEN + 8 이상
 */
const char *eg_fmt_endpoint(int family, const union eg_addr *a, uint16_t port,
                            char *buf, size_t len);

// inode_map.c

// /proc/<pid>/fd 전체 순회로 소켓 inode -> pid 맵 생성, 스캔당 1회 호출
int build_inode_map(struct eg_inode_map *out);

// inode를 가진 최소 pid, 없으면 -1
pid_t inode_map_find(const struct eg_inode_map *map, unsigned long inode);

/**
 * inode를 가진 모든 pid를 pids에 최대 max개 저장
 * 반환값: 저장한 개수
 */
int inode_map_find_all(const struct eg_inode_map *map, unsigned long inode,
                       pid_t *pids, int max);

// proc_info.c

// 프로세스 종료 시 -1, exe/cwd 권한 부족은 빈 문자열로 성공 처리
int get_proc_info(pid_t pid, struct eg_proc_info *out);

// 셸(comm 또는 exe 이름)이고 fd 0, 1이 모두 소켓이면 1, 아니면 0, 실패 시 -1
int is_shell_on_socket(pid_t pid);

/**
 * 셸이고 fd 0, 1이 모두 conn_inode 소켓이면 1, 아니면 0, 실패 시 -1
 * 유닉스 소켓쌍 stdio를 가진 셸은 0
 */
int is_reverse_shell(pid_t pid, unsigned long conn_inode);

#endif // EGRIX_SCANNER_H
