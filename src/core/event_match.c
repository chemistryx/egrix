#include "core/event_match.h"
#include "scan/proc_info.h"

#include <arpa/inet.h>
#include <string.h>
#include <strings.h>

static int match_node(const struct eg_event_filter *f, int idx,
                      const struct eg_event_record *r);
static int match_compare(const struct eg_filter_node *n,
                         const struct eg_event_record *r);
static int match_text(const char *value, enum eg_filter_op op,
                      const char *want);
static int match_number(double value, enum eg_filter_op op,
                        double want);
static int match_addr(const struct eg_filter_node *n, int family,
                      const union eg_addr *a);
static int prefix_equal(const unsigned char *a, const unsigned char *b,
                        int bits);
static int match_anywhere(const struct eg_event_record *r, const char *want);
static const char *text_field(const struct eg_event_record *r,
                              enum eg_filter_field id);
static int number_field(const struct eg_event_record *r,
                        enum eg_filter_field id, double *out);
static const char *source_name(const struct eg_event_record *r);
static const char *message_of(const struct eg_event_record *r);


int event_match(const struct eg_event_filter *f,
                const struct eg_event_record *r)
{
    if (f->root < 0)
        return 1;
    return match_node(f, f->root, r);
}


static int match_node(const struct eg_event_filter *f, int idx,
                      const struct eg_event_record *r)
{
    const struct eg_filter_node *n = &f->nodes[idx];
    switch (n->type) {
    case EG_FNODE_AND:
        return match_node(f, n->left, r) && match_node(f, n->right, r);
    case EG_FNODE_OR:
        return match_node(f, n->left, r) || match_node(f, n->right, r);
    case EG_FNODE_NOT:
        return !match_node(f, n->left, r);
    case EG_FNODE_CMP:
        return match_compare(n, r);
    case EG_FNODE_TEXT:
        return match_anywhere(r, n->text);
    }
    return 0;
}

static int match_compare(const struct eg_filter_node *n,
                         const struct eg_event_record *r)
{
    const struct eg_conn *c = &r->conn;
    if (n->field == EG_FIELD_SRC)
        return match_addr(n, c->family, &c->laddr);
    if (n->field == EG_FIELD_DST)
        return match_addr(n, c->family, &c->raddr);

    double value;
    if (number_field(r, n->field, &value) == 0)
        return match_number(value, n->op, n->number);
    if (n->field == EG_FIELD_CONF)
        return 0;

    return match_text(text_field(r, n->field), n->op, n->text);
}

static int match_text(const char *value, enum eg_filter_op op,
                      const char *want)
{
    if (op == EG_OP_CONTAINS)
        return strcasestr(value, want) != NULL;

    int equal = strcasecmp(value, want) == 0;
    if (op == EG_OP_NE)
        return !equal;
    return equal;
}

static int match_number(double value, enum eg_filter_op op,
                        double want)
{
    switch (op) {
    case EG_OP_EQ:
        return value == want;
    case EG_OP_NE:
        return value != want;
    case EG_OP_LT:
        return value < want;
    case EG_OP_LE:
        return value <= want;
    case EG_OP_GT:
        return value > want;
    case EG_OP_GE:
        return value >= want;
    case EG_OP_CONTAINS:
        break;
    }
    return 0;
}

/**
 * 주소가 필터 값(접두사 범위)에 속하는지 비교, !=는 결과 반전
 * IPv6 연결의 IPv4 매핑 주소(::ffff:a.b.c.d)는 IPv4 값과도 비교
 */
static int match_addr(const struct eg_filter_node *n, int family,
                      const union eg_addr *a)
{
    static const unsigned char V4_MAPPED[12] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff
    };
    const unsigned char *want = (const unsigned char *)&n->addr;
    const unsigned char *bytes = NULL;

    if (family == AF_INET && n->family == AF_INET)
        bytes = (const unsigned char *)&a->v4;
    else if (family == AF_INET6 && n->family == AF_INET6)
        bytes = a->v6.s6_addr;
    else if (family == AF_INET6 && n->family == AF_INET &&
             memcmp(a->v6.s6_addr, V4_MAPPED, sizeof(V4_MAPPED)) == 0)
        bytes = a->v6.s6_addr + sizeof(V4_MAPPED);

    int inside = bytes != NULL && prefix_equal(bytes, want, n->prefix);
    if (n->op == EG_OP_NE)
        return !inside;
    return inside;
}

// 앞쪽 bits 비트가 같으면 1
static int prefix_equal(const unsigned char *a, const unsigned char *b,
                        int bits)
{
    int full = bits / 8;
    if (memcmp(a, b, (size_t)full) != 0)
        return 0;

    int rest = bits % 8;
    if (rest == 0)
        return 1;
    unsigned char mask = (unsigned char)(0xff << (8 - rest));
    return (a[full] & mask) == (b[full] & mask);
}

// 필드 없는 단어 검색, 주요 문자열 중 하나라도 포함하면 일치
static int match_anywhere(const struct eg_event_record *r, const char *want)
{
    char local[INET6_ADDRSTRLEN + 8];
    char remote[INET6_ADDRSTRLEN + 8];
    const struct eg_conn *c = &r->conn;
    eg_fmt_endpoint(c->family, &c->laddr, c->lport, local, sizeof(local));
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));
    char signals[EG_MAX_SIGNALS * (EG_SIGNAL_LEN + 2)];
    judgement_join_signals(&r->judgement, signals, sizeof(signals));

    const char *values[] = {
        r->tag, r->comm, r->user, r->exe, r->proc.cmdline, r->proc.parent,
        local, remote, r->message, r->judgement.category,
        signals, r->judgement.reason,
    };
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        if (strcasestr(values[i], want) != NULL)
            return 1;
    }
    return 0;
}

static const char *text_field(const struct eg_event_record *r,
                              enum eg_filter_field id)
{
    switch (id) {
    case EG_FIELD_TAG:
        return r->tag;
    case EG_FIELD_PROC:
        return proc_name(r->exe, r->comm);
    case EG_FIELD_USER:
        return r->user;
    case EG_FIELD_EXE:
        return r->exe;
    case EG_FIELD_CMD:
        return r->proc.cmdline;
    case EG_FIELD_CATEGORY:
        return r->judgement.category;
    case EG_FIELD_SOURCE:
        return source_name(r);
    case EG_FIELD_MSG:
        return message_of(r);
    default:
        return "";
    }
}

// 숫자 필드 값을 out에 저장, 숫자 필드가 아니거나 값이 없으면 -1
static int number_field(const struct eg_event_record *r,
                        enum eg_filter_field id, double *out)
{
    switch (id) {
    case EG_FIELD_PID:
        *out = r->pid;
        return 0;
    case EG_FIELD_SPORT:
        *out = r->conn.lport;
        return 0;
    case EG_FIELD_DPORT:
        *out = r->conn.rport;
        return 0;
    case EG_FIELD_CONF:
        if (!r->has_judgement)
            return -1;
        *out = r->judgement.confidence;
        return 0;
    default:
        return -1;
    }
}

// 판정 출처를 필터 값 이름으로 변환 ("LLM(cached)" -> "cache"), 판정 없으면 ""
static const char *source_name(const struct eg_event_record *r)
{
    if (!r->has_judgement)
        return "";
    if (strcmp(r->judgement.source, "LLM(cached)") == 0)
        return "cache";
    return r->judgement.source;
}

// msg 필드 값, 메시지가 없으면 판정 이유로 대체
static const char *message_of(const struct eg_event_record *r)
{
    if (r->message[0] != '\0')
        return r->message;
    return r->judgement.reason;
}
