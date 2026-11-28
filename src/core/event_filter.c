#include "core/event_filter.h"

#include <arpa/inet.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum field_kind {
    KIND_TEXT,
    KIND_NUMBER,
    KIND_ADDR,
};

struct field_def {
    const char *name;
    enum eg_filter_field id;
    enum field_kind kind;
};

static const struct field_def FIELDS[] = {
    { "event", EG_FIELD_EVENT, KIND_TEXT },
    { "process", EG_FIELD_PROCESS, KIND_TEXT },
    { "pid", EG_FIELD_PID, KIND_NUMBER },
    { "user", EG_FIELD_USER, KIND_TEXT },
    { "exe", EG_FIELD_EXE, KIND_TEXT },
    { "cmdline", EG_FIELD_CMDLINE, KIND_TEXT },
    { "source", EG_FIELD_SOURCE, KIND_ADDR },
    { "destination", EG_FIELD_DESTINATION, KIND_ADDR },
    { "sport", EG_FIELD_SPORT, KIND_NUMBER },
    { "dport", EG_FIELD_DPORT, KIND_NUMBER },
    { "category", EG_FIELD_CATEGORY, KIND_TEXT },
    { "judge", EG_FIELD_JUDGE, KIND_TEXT },
    { "confidence", EG_FIELD_CONFIDENCE, KIND_NUMBER },
    { "message", EG_FIELD_MESSAGE, KIND_TEXT },
};

#define FIELD_COUNT (int)(sizeof(FIELDS) / sizeof(FIELDS[0]))

enum token_type {
    TOK_END,
    TOK_WORD,
    TOK_STRING, // 따옴표로 감싼 값
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_AND,
    TOK_OR,
    TOK_NOT,
    TOK_OP, // 비교 연산자
};

struct token {
    enum token_type type;
    enum eg_filter_op op;
    char text[EG_FILTER_VALUE_LEN];
    int pos; // 식에서 시작 위치 (1부터)
};

struct parser {
    const char *s;
    size_t i;
    struct token tok;
    struct eg_event_filter *f;
    char *err;
    size_t err_len;
    int failed;
};

static void fail(struct parser *p, const char *fmt, ...);
static void fail_unexpected(struct parser *p);
static void next_token(struct parser *p);
static int read_quoted(struct parser *p);
static int read_symbol(struct parser *p);
static void read_word(struct parser *p);
static int new_node(struct parser *p, enum eg_filter_node_type type);
static int parse_or(struct parser *p);
static int parse_and(struct parser *p);
static int parse_unary(struct parser *p);
static int parse_primary(struct parser *p);
static int parse_compare(struct parser *p, const struct field_def *field,
                         int name_pos);
static int set_value(struct parser *p, struct eg_filter_node *n,
                     const struct field_def *field);
static int parse_addr(const char *text, struct eg_filter_node *n);
static int op_allowed(enum field_kind kind, enum eg_filter_op op);
static const struct field_def *find_field(const char *name);
static const char *op_name(enum eg_filter_op op);


int event_filter_parse(const char *text, struct eg_event_filter *f,
                       char *err, size_t err_len)
{
    struct parser p = { .s = text, .f = f, .err = err, .err_len = err_len };
    memset(f, 0, sizeof(*f));
    f->root = -1;
    err[0] = '\0';

    if (strlen(text) > EG_FILTER_MAX_LEN) {
        fail(&p, "filter too long (max %d)", EG_FILTER_MAX_LEN);
        return -1;
    }

    next_token(&p);
    if (p.failed)
        return -1;
    if (p.tok.type == TOK_END)
        return 0;

    int root = parse_or(&p);
    if (p.tok.type != TOK_END)
        fail_unexpected(&p);
    if (p.failed)
        return -1;

    f->root = root;
    return 0;
}



// 첫 오류 문구만 저장
static void fail(struct parser *p, const char *fmt, ...)
{
    if (p->failed)
        return;
    p->failed = 1;

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err, p->err_len, fmt, ap);
    va_end(ap);
}

static void fail_unexpected(struct parser *p)
{
    if (p->tok.type == TOK_END)
        fail(p, "unexpected end of filter at %d", p->tok.pos);
    else
        fail(p, "unexpected '%s' at %d", p->tok.text, p->tok.pos);
}

static void next_token(struct parser *p)
{
    while (p->s[p->i] == ' ' || p->s[p->i] == '\t')
        p->i++;

    struct token *t = &p->tok;
    t->pos = (int)p->i + 1;
    t->text[0] = '\0';

    if (p->s[p->i] == '\0') {
        t->type = TOK_END;
        return;
    }
    if (p->s[p->i] == '"') {
        if (read_quoted(p) < 0) {
            fail(p, "unclosed quote at %d", t->pos);
            t->type = TOK_END;
        }
        return;
    }
    if (read_symbol(p) == 0)
        return;
    read_word(p);
}

// 따옴표로 감싼 문자열 읽기 (\" 와 \\ 허용), 닫는 따옴표가 없으면 -1
static int read_quoted(struct parser *p)
{
    struct token *t = &p->tok;
    size_t len = 0;
    p->i++;

    while (p->s[p->i] != '"') {
        char c = p->s[p->i];
        if (c == '\0')
            return -1;
        if (c == '\\' && p->s[p->i + 1] != '\0')
            c = p->s[++p->i];
        if (len < sizeof(t->text) - 1)
            t->text[len++] = c;
        p->i++;
    }
    p->i++;
    t->text[len] = '\0';
    t->type = TOK_STRING;
    return 0;
}

// 괄호와 연산자 기호 읽기, 기호가 아니면 -1
static int read_symbol(struct parser *p)
{
    static const struct {
        const char *text;
        enum token_type type;
        enum eg_filter_op op;
    } SYMBOLS[] = {
        { "&&", TOK_AND, EG_OP_EQ }, { "||", TOK_OR, EG_OP_EQ },
        { "==", TOK_OP, EG_OP_EQ }, { "!=", TOK_OP, EG_OP_NE },
        { "<=", TOK_OP, EG_OP_LE }, { ">=", TOK_OP, EG_OP_GE },
        { "<", TOK_OP, EG_OP_LT }, { ">", TOK_OP, EG_OP_GT },
        { "!", TOK_NOT, EG_OP_EQ }, { "(", TOK_LPAREN, EG_OP_EQ },
        { ")", TOK_RPAREN, EG_OP_EQ },
    };

    const char *at = p->s + p->i;
    for (size_t k = 0; k < sizeof(SYMBOLS) / sizeof(SYMBOLS[0]); k++) {
        size_t len = strlen(SYMBOLS[k].text);
        if (strncmp(at, SYMBOLS[k].text, len) != 0)
            continue;
        p->tok.type = SYMBOLS[k].type;
        p->tok.op = SYMBOLS[k].op;
        snprintf(p->tok.text, sizeof(p->tok.text), "%s", SYMBOLS[k].text);
        p->i += len;
        return 0;
    }
    return -1;
}

// 공백이나 기호 전까지 단어 읽기, and, or, not, contains는 연산자로 처리
static void read_word(struct parser *p)
{
    struct token *t = &p->tok;
    size_t start = p->i;
    size_t len = strcspn(p->s + start, " \t\"()!=<>&|");
    p->i += len;

    if (len == 0) {
        // 단독 '=', '&', '|'는 허용하지 않음
        fail(p, "unexpected '%c' at %d", p->s[start], t->pos);
        t->type = TOK_END;
        return;
    }
    if (len >= sizeof(t->text)) {
        fail(p, "value too long at %d", t->pos);
        t->type = TOK_END;
        return;
    }

    memcpy(t->text, p->s + start, len);
    t->text[len] = '\0';
    t->type = TOK_WORD;

    if (strcasecmp(t->text, "and") == 0) {
        t->type = TOK_AND;
    } else if (strcasecmp(t->text, "or") == 0) {
        t->type = TOK_OR;
    } else if (strcasecmp(t->text, "not") == 0) {
        t->type = TOK_NOT;
    } else if (strcasecmp(t->text, "contains") == 0) {
        t->type = TOK_OP;
        t->op = EG_OP_CONTAINS;
    }
}

// 노드 하나 할당, 가득 차면 -1
static int new_node(struct parser *p, enum eg_filter_node_type type)
{
    if (p->f->count >= EG_FILTER_MAX_NODES) {
        fail(p, "too many terms (max %d)", EG_FILTER_MAX_NODES);
        return -1;
    }

    int idx = p->f->count++;
    p->f->nodes[idx].type = type;
    return idx;
}

static int parse_or(struct parser *p)
{
    int left = parse_and(p);
    while (!p->failed && p->tok.type == TOK_OR) {
        next_token(p);
        int right = parse_and(p);
        int idx = new_node(p, EG_FNODE_OR);
        if (p->failed)
            return -1;
        p->f->nodes[idx].left = left;
        p->f->nodes[idx].right = right;
        left = idx;
    }
    return left;
}

static int parse_and(struct parser *p)
{
    int left = parse_unary(p);
    while (!p->failed && p->tok.type == TOK_AND) {
        next_token(p);
        int right = parse_unary(p);
        int idx = new_node(p, EG_FNODE_AND);
        if (p->failed)
            return -1;
        p->f->nodes[idx].left = left;
        p->f->nodes[idx].right = right;
        left = idx;
    }
    return left;
}

static int parse_unary(struct parser *p)
{
    if (p->tok.type != TOK_NOT)
        return parse_primary(p);

    next_token(p);
    int child = parse_unary(p);
    int idx = new_node(p, EG_FNODE_NOT);
    if (p->failed)
        return -1;
    p->f->nodes[idx].left = child;
    return idx;
}

// 괄호 식, "필드 연산자 값" 비교, 필드 없는 단어 중 하나를 파싱
static int parse_primary(struct parser *p)
{
    if (p->failed)
        return -1;

    if (p->tok.type == TOK_LPAREN) {
        int open_pos = p->tok.pos;
        next_token(p);
        int inner = parse_or(p);
        if (!p->failed && p->tok.type != TOK_RPAREN)
            fail(p, "missing ')' for '(' at %d", open_pos);
        next_token(p);
        return inner;
    }

    if (p->tok.type != TOK_WORD && p->tok.type != TOK_STRING) {
        fail_unexpected(p);
        return -1;
    }

    struct token word = p->tok;
    next_token(p);
    if (p->tok.type == TOK_OP && word.type == TOK_WORD) {
        const struct field_def *field = find_field(word.text);
        if (field == NULL) {
            fail(p, "unknown field '%s' at %d", word.text, word.pos);
            return -1;
        }
        return parse_compare(p, field, word.pos);
    }

    int idx = new_node(p, EG_FNODE_TEXT);
    if (p->failed)
        return -1;
    snprintf(p->f->nodes[idx].text, EG_FILTER_VALUE_LEN, "%s", word.text);
    return idx;
}

// 현재 토큰이 연산자인 상태에서 "연산자 값" 처리
static int parse_compare(struct parser *p, const struct field_def *field,
                         int name_pos)
{
    enum eg_filter_op op = p->tok.op;
    if (!op_allowed(field->kind, op)) {
        fail(p, "'%s' not allowed for %s at %d", op_name(op), field->name,
             p->tok.pos);
        return -1;
    }

    next_token(p);
    if (p->tok.type != TOK_WORD && p->tok.type != TOK_STRING) {
        fail(p, "missing value for %s at %d", field->name, name_pos);
        return -1;
    }

    int idx = new_node(p, EG_FNODE_CMP);
    if (p->failed)
        return -1;
    struct eg_filter_node *n = &p->f->nodes[idx];
    n->field = field->id;
    n->op = op;
    if (set_value(p, n, field) < 0)
        return -1;

    next_token(p);
    return idx;
}

// 필드 종류에 맞게 값 해석, 형식이 틀리면 -1
static int set_value(struct parser *p, struct eg_filter_node *n,
                     const struct field_def *field)
{
    const char *text = p->tok.text;
    snprintf(n->text, sizeof(n->text), "%s", text);

    if (field->kind == KIND_NUMBER) {
        char *end;
        n->number = strtod(text, &end);
        if (end == text || *end != '\0') {
            fail(p, "invalid number '%s' at %d", text, p->tok.pos);
            return -1;
        }
    }
    if (field->kind == KIND_ADDR && parse_addr(text, n) < 0) {
        fail(p, "invalid address '%s' at %d", text, p->tok.pos);
        return -1;
    }
    return 0;
}

// "1.2.3.4", "10.0.0.0/8", "::1", "fe80::/10" 형식 주소 해석, 틀리면 -1
static int parse_addr(const char *text, struct eg_filter_node *n)
{
    char host[INET6_ADDRSTRLEN];
    size_t host_len = strcspn(text, "/");
    if (host_len >= sizeof(host))
        return -1;
    memcpy(host, text, host_len);
    host[host_len] = '\0';

    int max_bits;
    if (inet_pton(AF_INET, host, &n->addr) == 1) {
        n->family = AF_INET;
        max_bits = 32;
    } else if (inet_pton(AF_INET6, host, &n->addr) == 1) {
        n->family = AF_INET6;
        max_bits = 128;
    } else {
        return -1;
    }

    n->prefix = max_bits;
    if (text[host_len] == '\0')
        return 0;

    char *end;
    long bits = strtol(text + host_len + 1, &end, 10);
    if (end == text + host_len + 1 || *end != '\0' || bits < 0 ||
        bits > max_bits)
        return -1;
    n->prefix = (int)bits;
    return 0;
}

static int op_allowed(enum field_kind kind, enum eg_filter_op op)
{
    if (op == EG_OP_EQ || op == EG_OP_NE)
        return 1;
    if (kind == KIND_TEXT)
        return op == EG_OP_CONTAINS;
    if (kind == KIND_NUMBER)
        return op != EG_OP_CONTAINS;
    return 0;
}

static const struct field_def *find_field(const char *name)
{
    for (int i = 0; i < FIELD_COUNT; i++) {
        if (strcasecmp(FIELDS[i].name, name) == 0)
            return &FIELDS[i];
    }
    return NULL;
}

static const char *op_name(enum eg_filter_op op)
{
    switch (op) {
    case EG_OP_EQ:
        return "==";
    case EG_OP_NE:
        return "!=";
    case EG_OP_CONTAINS:
        return "contains";
    case EG_OP_LT:
        return "<";
    case EG_OP_LE:
        return "<=";
    case EG_OP_GT:
        return ">";
    case EG_OP_GE:
        return ">=";
    }
    return "?";
}
