// /proc/net/tcp{,6} 파싱과 아웃바운드 판별
#include "scan/tcp_table.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_line(const char *line, struct eg_conn_table *out);
static int parse_hex_addr(const char *hex, int *family, union eg_addr *out);
static void add_listen_port(struct eg_conn_table *t, uint16_t port);


void eg_conn_table_reset(struct eg_conn_table *t)
{
    t->n_conns = 0;
    t->n_listen = 0;
    t->truncated = 0;
}

int parse_tcp_table(const char *path, struct eg_conn_table *out)
{
    FILE *fp = fopen(path, "re");
    if (fp == NULL)
        return -1;

    char line[512];
    if (fgets(line, sizeof(line), fp) == NULL) { // 헤더 건너뜀
        fclose(fp);
        return -1;
    }

    while (fgets(line, sizeof(line), fp) != NULL)
        parse_line(line, out);

    fclose(fp);
    return 0;
}

int is_outbound(const struct eg_conn_table *table, const struct eg_conn *c)
{
    if (c->state != EG_TCP_ESTABLISHED)
        return 0;

    for (int i = 0; i < table->n_listen; i++) {
        if (table->listen_ports[i] == c->lport)
            return 0; // 인바운드
    }
    return 1;
}

const char *eg_fmt_endpoint(int family, const union eg_addr *a, uint16_t port,
                            char *buf, size_t len)
{
    const void *src = &a->v6;
    if (family == AF_INET)
        src = &a->v4;

    char ip[INET6_ADDRSTRLEN];
    if (inet_ntop(family, src, ip, sizeof(ip)) == NULL)
        snprintf(ip, sizeof(ip), "?");

    if (family == AF_INET6)
        snprintf(buf, len, "[%s]:%u", ip, (unsigned)port);
    else
        snprintf(buf, len, "%s:%u", ip, (unsigned)port);
    return buf;
}


/**
 * 한 줄 파싱 후 LISTEN은 포트 목록, ESTABLISHED는 conns에 추가
 * 그 외 상태나 형식 오류는 -1
 */
static int parse_line(const char *line, struct eg_conn_table *out)
{
    char lhex[33], rhex[33];
    unsigned int lport, rport, st, uid;
    unsigned long inode;

    // %* 필드는 값 저장 없이 건너뜀
    int n = sscanf(line,
                   " %*d:" // sl
                   " %32[0-9A-Fa-f]:%X" // local_address
                   " %32[0-9A-Fa-f]:%X" // rem_address
                   " %X" // st
                   " %*X:%*X %*X:%*X %*X" // tx:rx tr:when retrnsmt
                   " %u %*d %lu", // uid timeout inode
                   lhex, &lport, rhex, &rport, &st, &uid, &inode);
    if (n != 7)
        return -1;

    // %X 값이 포트 번호 그대로, ntohs 금지
    if (st == EG_TCP_LISTEN) {
        add_listen_port(out, (uint16_t)lport);
        return 0;
    }
    if (st != EG_TCP_ESTABLISHED)
        return -1;

    if (out->n_conns >= EG_MAX_CONNS) {
        out->truncated = 1;
        return -1;
    }

    struct eg_conn *c = &out->conns[out->n_conns];
    int lfam, rfam;
    if (parse_hex_addr(lhex, &lfam, &c->laddr) < 0)
        return -1;
    if (parse_hex_addr(rhex, &rfam, &c->raddr) < 0)
        return -1;
    if (lfam != rfam)
        return -1;

    c->family = lfam;
    c->lport = (uint16_t)lport;
    c->rport = (uint16_t)rport;
    c->state = (int)st;
    c->uid = (uid_t)uid;
    c->inode = inode;
    out->n_conns++;
    return 0;
}

/**
 * /proc/net/tcp 주소 hex 문자열 -> eg_addr 변환
 * 커널이 32비트 워드 단위로 출력하므로 바이트 순서 변환 없이 그대로 복사
 */
static int parse_hex_addr(const char *hex, int *family, union eg_addr *out)
{
    size_t len = strlen(hex);

    if (len == 8) {
        *family = AF_INET;
        out->v4.s_addr = (in_addr_t)strtoul(hex, NULL, 16);
        return 0;
    }
    if (len != 32)
        return -1;

    *family = AF_INET6;
    for (int i = 0; i < 4; i++) {
        char word[9];
        memcpy(word, hex + i * 8, 8);
        word[8] = '\0';

        uint32_t value = (uint32_t)strtoul(word, NULL, 16);
        memcpy(&out->v6.s6_addr[i * 4], &value, 4);
    }
    return 0;
}

static void add_listen_port(struct eg_conn_table *t, uint16_t port)
{
    for (int i = 0; i < t->n_listen; i++) {
        if (t->listen_ports[i] == port)
            return; // 중복
    }

    if (t->n_listen >= EG_MAX_LISTEN) {
        t->truncated = 1;
        return;
    }
    t->listen_ports[t->n_listen++] = port;
}
