#include "detect/detector.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

static void trim_partial_utf8(char *s);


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
                              const char **reason, const char **reason_ko)
{
    if (policy_allows(p, pi->exe, c->rport)) {
        *reason = "allowed by policy";
        *reason_ko = "허용 정책에 따라 허용";
        return EG_VERDICT_ALLOW;
    }

    *reason = "no matching rule, awaiting LLM";
    *reason_ko = "일치하는 규칙이 없어 LLM 판정 대기";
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

void judgement_set_reason(struct eg_judgement *j, const char *en,
                          const char *ko)
{
    snprintf(j->reason, sizeof(j->reason), "%s", en);
    snprintf(j->reason_ko, sizeof(j->reason_ko), "%s", ko);
    trim_partial_utf8(j->reason);
    trim_partial_utf8(j->reason_ko);
}

void judgement_add_signal(struct eg_judgement *j, const char *signal)
{
    if (j->signal_count >= EG_MAX_SIGNALS)
        return;
    snprintf(j->signals[j->signal_count], EG_SIGNAL_LEN, "%s", signal);
    j->signal_count++;
}

void judgement_join_signals(const struct eg_judgement *j, char *out,
                            size_t size)
{
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < j->signal_count && used < size; i++) {
        int n = snprintf(out + used, size - used, "%s%s",
                         (i > 0) ? ", " : "", j->signals[i]);
        if (n < 0)
            break;
        used += (size_t)n;
    }
}

// 끝에 잘린 UTF-8 글자가 있으면 제거 (이어지는 바이트 개수로 판단)
static void trim_partial_utf8(char *s)
{
    size_t len = strlen(s);
    size_t start = len;
    while (start > 0 && ((unsigned char)s[start - 1] & 0xC0) == 0x80)
        start--;
    if (start == 0)
        return;

    unsigned char lead = (unsigned char)s[start - 1];
    size_t need = 1;
    if ((lead & 0xE0) == 0xC0)
        need = 2;
    else if ((lead & 0xF0) == 0xE0)
        need = 3;
    else if ((lead & 0xF8) == 0xF0)
        need = 4;
    if (len - (start - 1) < need)
        s[start - 1] = '\0';
}
