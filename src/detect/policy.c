// 정책 파일 로드와 허용 목록 조회
#include "detect/policy.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_line(char *line, struct eg_policy *out);
static int add_allow_rule(struct eg_policy *out, const char *exe,
                          const char *port);
static int set_block_timeout(struct eg_policy *out, const char *value);
static int set_llm_option(struct eg_policy *out, const char *key,
                          const char *value);
static int parse_yes_no(const char *value, int *out);
static int set_web_addr(struct eg_policy *out, const char *value);
static int set_web_port(struct eg_policy *out, const char *value);


int policy_load(const char *path, struct eg_policy *out)
{
    FILE *fp = fopen(path, "re");
    if (fp == NULL)
        return -1;

    out->n_rules = 0;
    out->block_timeout = EG_DEFAULT_BLOCK_TIMEOUT;
    snprintf(out->llm_model, sizeof(out->llm_model), "%s",
             EG_DEFAULT_LLM_MODEL);
    out->llm_api = EG_LLM_API_RESPONSES;
    out->llm_threshold = EG_DEFAULT_LLM_THRESHOLD;
    out->hold_pending = 0;
    snprintf(out->web_addr, sizeof(out->web_addr), "%s", EG_DEFAULT_WEB_ADDR);
    out->web_port = EG_DEFAULT_WEB_PORT;

    char line[1024];
    int lineno = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {
        lineno++;
        if (parse_line(line, out) < 0)
            fprintf(stderr, "policy: %s:%d: invalid line, skipped\n",
                    path, lineno);
    }

    fclose(fp);
    return 0;
}

int policy_allows(const struct eg_policy *p, const char *exe, uint16_t port)
{
    if (exe[0] == '\0')
        return 0; // exe를 읽지 못한 프로세스

    for (int i = 0; i < p->n_rules; i++) {
        const struct eg_allow_rule *r = &p->rules[i];
        if (strcmp(r->exe, exe) != 0)
            continue;
        if (r->port == 0 || r->port == port)
            return 1;
    }
    return 0;
}


// 빈 줄과 주석은 0, 형식 오류는 -1
static int parse_line(char *line, struct eg_policy *out)
{
    char *hash = strchr(line, '#');
    if (hash != NULL)
        *hash = '\0';

    // 폭 지정은 각 버퍼 크기 - 1
    char key[32];
    char arg1[EG_RULE_EXE_LEN];
    char arg2[16];
    int n = sscanf(line, "%31s %511s %15s", key, arg1, arg2);
    if (n <= 0)
        return 0;

    if (strcmp(key, "allow") == 0 && n == 3)
        return add_allow_rule(out, arg1, arg2);
    if (strcmp(key, "block_timeout") == 0 && n == 2)
        return set_block_timeout(out, arg1);
    if (strncmp(key, "llm_", 4) == 0 && n == 2)
        return set_llm_option(out, key, arg1);
    if (strcmp(key, "hold_pending") == 0 && n == 2)
        return parse_yes_no(arg1, &out->hold_pending);
    if (strcmp(key, "web_addr") == 0 && n == 2)
        return set_web_addr(out, arg1);
    if (strcmp(key, "web_port") == 0 && n == 2)
        return set_web_port(out, arg1);
    return -1;
}

static int add_allow_rule(struct eg_policy *out, const char *exe,
                          const char *port)
{
    if (exe[0] != '/')
        return -1; // 절대 경로만 허용
    if (out->n_rules >= EG_MAX_RULES)
        return -1;

    long value = 0;
    if (strcmp(port, "*") != 0) {
        char *end;
        value = strtol(port, &end, 10);
        if (*end != '\0' || value < 1 || value > 65535)
            return -1;
    }

    struct eg_allow_rule *r = &out->rules[out->n_rules];
    snprintf(r->exe, sizeof(r->exe), "%s", exe);
    r->port = (uint16_t)value;
    out->n_rules++;
    return 0;
}

static int set_block_timeout(struct eg_policy *out, const char *value)
{
    char *end;
    long sec = strtol(value, &end, 10);
    if (*end != '\0' || sec < 1)
        return -1;

    out->block_timeout = (int)sec;
    return 0;
}

static int set_llm_option(struct eg_policy *out, const char *key,
                          const char *value)
{
    if (strcmp(key, "llm_model") == 0) {
        snprintf(out->llm_model, sizeof(out->llm_model), "%s", value);
        return 0;
    }

    if (strcmp(key, "llm_api") == 0) {
        if (strcmp(value, "responses") == 0)
            out->llm_api = EG_LLM_API_RESPONSES;
        else if (strcmp(value, "chat") == 0)
            out->llm_api = EG_LLM_API_CHAT;
        else
            return -1;
        return 0;
    }

    if (strcmp(key, "llm_threshold") == 0) {
        char *end;
        double th = strtod(value, &end);
        if (*end != '\0' || th < 0.0 || th > 1.0)
            return -1;
        out->llm_threshold = th;
        return 0;
    }
    return -1;
}

// "yes" -> 1, "no" -> 0, 그 외 -1
static int parse_yes_no(const char *value, int *out)
{
    if (strcmp(value, "yes") == 0)
        *out = 1;
    else if (strcmp(value, "no") == 0)
        *out = 0;
    else
        return -1;
    return 0;
}

// IPv4 주소 형식만 허용
static int set_web_addr(struct eg_policy *out, const char *value)
{
    struct in_addr addr;
    if (inet_pton(AF_INET, value, &addr) != 1)
        return -1;

    snprintf(out->web_addr, sizeof(out->web_addr), "%s", value);
    return 0;
}

static int set_web_port(struct eg_policy *out, const char *value)
{
    char *end;
    long port = strtol(value, &end, 10);
    if (*end != '\0' || port < 1 || port > 65535)
        return -1;

    out->web_port = (int)port;
    return 0;
}
