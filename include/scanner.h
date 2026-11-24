/**
 * /proc 기반 TCP 연결 수집과 프로세스 정보 조회
 * 반환값: 성공 0, 실패 -1
 * eg_conn_table, eg_inode_map은 크기가 커서 static 또는 malloc 할당 필요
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

#endif // EGRIX_SCANNER_H
