#include "core/config.h"
#include "core/logger.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int parse_line(char *line, struct eg_config *out);
static int apply_option(struct eg_config *out, const char *key,
                        const char *value);
static int parse_int(const char *value, long min, long max, int *out);
static int parse_double(const char *value, double min, double max,
                        double *out);
static int parse_yes_no(const char *value, int *out);
static int parse_llm_api(const char *value, enum eg_llm_api *out);
static int parse_ipv4(const char *value, char *out, size_t size);
static int copy_value(const char *value, char *out, size_t size);
static void to_absolute(char *path, size_t size);


void config_defaults(struct eg_config *out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->pid_file, sizeof(out->pid_file), "%s", EG_DEFAULT_PID_FILE);
    snprintf(out->policy_file, sizeof(out->policy_file), "%s",
             EG_DEFAULT_POLICY_FILE);
    out->block_timeout = EG_DEFAULT_BLOCK_TIMEOUT;
    out->hold_pending = 0;
    snprintf(out->llm_model, sizeof(out->llm_model), "%s",
             EG_DEFAULT_LLM_MODEL);
    out->llm_api = EG_LLM_API_RESPONSES;
    out->llm_threshold = EG_DEFAULT_LLM_THRESHOLD;
    snprintf(out->web_addr, sizeof(out->web_addr), "%s", EG_DEFAULT_WEB_ADDR);
    out->web_port = EG_DEFAULT_WEB_PORT;
    out->log_level = EG_LOG_INFO;
}

int config_load(const char *path, struct eg_config *out)
{
    FILE *fp = fopen(path, "re");
    if (fp == NULL)
        return -1;

    char line[PATH_MAX + 64];
    int lineno = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {
        lineno++;
        if (parse_line(line, out) < 0)
            log_warn("config: %s:%d: invalid line, skipped", path, lineno);
    }

    fclose(fp);

    to_absolute(out->pid_file, sizeof(out->pid_file));
    to_absolute(out->policy_file, sizeof(out->policy_file));
    to_absolute(out->log_file, sizeof(out->log_file));
    return 0;
}


// 빈 줄과 주석은 0, 형식 오류는 -1
static int parse_line(char *line, struct eg_config *out)
{
    char *hash = strchr(line, '#');
    if (hash != NULL)
        *hash = '\0';

    // 폭 지정은 각 버퍼 크기 - 1
    char key[32];
    char value[PATH_MAX];
    int n = sscanf(line, "%31s %4095s", key, value);
    if (n <= 0)
        return 0;
    if (n != 2)
        return -1;

    return apply_option(out, key, value);
}

static int apply_option(struct eg_config *out, const char *key,
                        const char *value)
{
    if (strcmp(key, "daemon") == 0)
        return parse_yes_no(value, &out->daemon);
    if (strcmp(key, "pid_file") == 0)
        return copy_value(value, out->pid_file, sizeof(out->pid_file));
    if (strcmp(key, "policy_file") == 0)
        return copy_value(value, out->policy_file, sizeof(out->policy_file));
    if (strcmp(key, "block_timeout") == 0)
        return parse_int(value, 1, 86400 * 30, &out->block_timeout);
    if (strcmp(key, "hold_pending") == 0)
        return parse_yes_no(value, &out->hold_pending);
    if (strcmp(key, "llm_model") == 0)
        return copy_value(value, out->llm_model, sizeof(out->llm_model));
    if (strcmp(key, "llm_api") == 0)
        return parse_llm_api(value, &out->llm_api);
    if (strcmp(key, "llm_threshold") == 0)
        return parse_double(value, 0.0, 1.0, &out->llm_threshold);
    if (strcmp(key, "web_addr") == 0)
        return parse_ipv4(value, out->web_addr, sizeof(out->web_addr));
    if (strcmp(key, "web_port") == 0)
        return parse_int(value, 1, 65535, &out->web_port);
    if (strcmp(key, "log_level") == 0)
        return log_parse_level(value, &out->log_level);
    if (strcmp(key, "syslog") == 0)
        return parse_yes_no(value, &out->syslog);
    if (strcmp(key, "log_file") == 0)
        return copy_value(value, out->log_file, sizeof(out->log_file));
    return -1; // 알 수 없는 키
}

static int parse_int(const char *value, long min, long max, int *out)
{
    char *end;
    long v = strtol(value, &end, 10);
    if (*end != '\0' || v < min || v > max)
        return -1;

    *out = (int)v;
    return 0;
}

static int parse_double(const char *value, double min, double max,
                        double *out)
{
    char *end;
    double v = strtod(value, &end);
    if (*end != '\0' || v < min || v > max)
        return -1;

    *out = v;
    return 0;
}

// "yes" -> 1, "no" -> 0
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

static int parse_llm_api(const char *value, enum eg_llm_api *out)
{
    if (strcmp(value, "responses") == 0)
        *out = EG_LLM_API_RESPONSES;
    else if (strcmp(value, "chat") == 0)
        *out = EG_LLM_API_CHAT;
    else
        return -1;
    return 0;
}

// IPv4 주소 형식만 허용
static int parse_ipv4(const char *value, char *out, size_t size)
{
    struct in_addr addr;
    if (inet_pton(AF_INET, value, &addr) != 1)
        return -1;

    return copy_value(value, out, size);
}

// 문자열 값 복사, out보다 길면 잘라서 넣지 않고 -1 (잘못된 값으로 처리)
static int copy_value(const char *value, char *out, size_t size)
{
    size_t len = strlen(value);
    if (len >= size)
        return -1;

    memcpy(out, value, len + 1);
    return 0;
}

// 상대 경로를 현재 디렉터리 기준 절대 경로로 변환, 빈 값과 절대 경로는 유지
static void to_absolute(char *path, size_t size)
{
    if (path[0] == '\0' || path[0] == '/')
        return;

    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) == NULL)
        return;

    size_t cwd_len = strlen(cwd);
    size_t path_len = strlen(path);
    if (cwd_len + 1 + path_len >= size)
        return; // 변환 결과가 버퍼보다 길면 원래 값 유지

    // "conf/x" -> "<cwd>/conf/x"
    memmove(path + cwd_len + 1, path, path_len + 1);
    memcpy(path, cwd, cwd_len);
    path[cwd_len] = '/';
}
