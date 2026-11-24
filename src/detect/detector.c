// 아웃바운드 연결 판정
#include "detect/detector.h"

#include <arpa/inet.h>


pid_t detect_reverse_shell(const struct eg_inode_map *map,
                           const struct eg_conn *c)
{
    pid_t holders[EG_MAX_HOLDERS];
    int n = inode_map_find_all(map, c->inode, holders, EG_MAX_HOLDERS);

    // 소켓 생성 프로세스의 자식 셸이 stdio로 보유한 경우까지 검사
    for (int i = 0; i < n; i++) {
        if (is_reverse_shell(holders[i], c->inode) == 1)
            return holders[i];
    }
    return -1;
}

enum eg_verdict detect_policy(const struct eg_policy *p,
                              const struct eg_conn *c,
                              const struct eg_proc_info *pi,
                              const char **reason)
{
    if (is_loopback_dst(c)) {
        *reason = "loopback destination";
        return EG_VERDICT_ALLOW;
    }
    if (policy_allows(p, pi->exe, c->rport)) {
        *reason = "allowed by policy";
        return EG_VERDICT_ALLOW;
    }

    *reason = "no matching rule, awaiting LLM";
    return EG_VERDICT_PENDING;
}

int is_loopback_dst(const struct eg_conn *c)
{
    if (c->family == AF_INET)
        return (ntohl(c->raddr.v4.s_addr) >> 24) == 127;

    const struct in6_addr *a = &c->raddr.v6;
    if (IN6_IS_ADDR_LOOPBACK(a))
        return 1;
    if (IN6_IS_ADDR_V4MAPPED(a) && a->s6_addr[12] == 127)
        return 1; // ::ffff:127.x.x.x
    return 0;
}

const char *eg_verdict_str(enum eg_verdict v)
{
    switch (v) {
    case EG_VERDICT_ALLOW:
        return "ALLOW";
    case EG_VERDICT_BLOCK:
        return "BLOCK";
    case EG_VERDICT_REVIEW:
        return "REVIEW";
    case EG_VERDICT_PENDING:
        return "PENDING";
    }
    return "?";
}
