#include "core/config.h"
#include "core/logger.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int parse_line(char *line, struct eg_config *out);
static int apply_option(struct eg_config *out, const char *key,
                        const char *value);
static int parse_int(const char *value, long min, long max, int *out);
static int parse_double(const char *value, double min, double max,
                        double *out);
static int parse_yes_no(const char *value, int *out);
static int parse_hold(const char *value, enum eg_hold_mode *out);
static int parse_review_default(const char *value, int *block);
static int parse_ipv4(const char *value, char *out, size_t size);
static int copy_value(const char *value, char *out, size_t size);
static void to_absolute(char *path, size_t size);
static void check_secret_mode(FILE *fp, const char *path,
                              const struct eg_config *cfg);


void config_defaults(struct eg_config *out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->pid_file, sizeof(out->pid_file), "%s", EG_DEFAULT_PID_FILE);
    snprintf(out->incident_dir, sizeof(out->incident_dir), "%s",
             EG_DEFAULT_INCIDENT_DIR);
    snprintf(out->policy_file, sizeof(out->policy_file), "%s",
             EG_DEFAULT_POLICY_FILE);
    out->block_timeout = EG_DEFAULT_BLOCK_TIMEOUT;
    out->hold = EG_HOLD_REVIEW;
    out->review_timeout = EG_DEFAULT_REVIEW_TIMEOUT;
    out->llm_threshold = EG_DEFAULT_LLM_THRESHOLD;
    snprintf(out->web_addr, sizeof(out->web_addr), "%s", EG_DEFAULT_WEB_ADDR);
    out->web_port = EG_DEFAULT_WEB_PORT;
    snprintf(out->web_root, sizeof(out->web_root), "%s", EG_DEFAULT_WEB_ROOT);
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

    check_secret_mode(fp, path, out);
    fclose(fp);

    to_absolute(out->pid_file, sizeof(out->pid_file));
    to_absolute(out->policy_file, sizeof(out->policy_file));
    to_absolute(out->log_file, sizeof(out->log_file));
    to_absolute(out->incident_dir, sizeof(out->incident_dir));
    to_absolute(out->api_key_file, sizeof(out->api_key_file));
    to_absolute(out->web_root, sizeof(out->web_root));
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
    if (strcmp(key, "incident_dir") == 0)
        return copy_value(value, out->incident_dir, sizeof(out->incident_dir));
    if (strcmp(key, "policy_file") == 0)
        return copy_value(value, out->policy_file, sizeof(out->policy_file));
    if (strcmp(key, "block_timeout") == 0)
        return parse_int(value, 1, 86400 * 30, &out->block_timeout);
    if (strcmp(key, "hold") == 0)
        return parse_hold(value, &out->hold);
    if (strcmp(key, "review_timeout") == 0)
        return parse_int(value, 1, 86400, &out->review_timeout);
    if (strcmp(key, "review_default") == 0)
        return parse_review_default(value, &out->review_block);
    if (strcmp(key, "api_key_file") == 0)
        return copy_value(value, out->api_key_file,
                          sizeof(out->api_key_file));
    if (strcmp(key, "llm_threshold") == 0)
        return parse_double(value, 0.0, 1.0, &out->llm_threshold);
    if (strcmp(key, "web_addr") == 0)
        return parse_ipv4(value, out->web_addr, sizeof(out->web_addr));
    if (strcmp(key, "web_port") == 0)
        return parse_int(value, 1, 65535, &out->web_port);
    if (strcmp(key, "web_root") == 0)
        return copy_value(value, out->web_root, sizeof(out->web_root));
    if (strcmp(key, "web_user") == 0)
        return copy_value(value, out->web_user, sizeof(out->web_user));
    if (strcmp(key, "web_password") == 0)
        return copy_value(value, out->web_password,
                          sizeof(out->web_password));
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

// "no", "review", "all" -> 일시정지 범위
static int parse_hold(const char *value, enum eg_hold_mode *out)
{
    if (strcmp(value, "no") == 0)
        *out = EG_HOLD_NO;
    else if (strcmp(value, "review") == 0)
        *out = EG_HOLD_REVIEW;
    else if (strcmp(value, "all") == 0)
        *out = EG_HOLD_ALL;
    else
        return -1;
    return 0;
}

// "allow" -> 0, "block" -> 1
static int parse_review_default(const char *value, int *block)
{
    if (strcmp(value, "allow") == 0)
        *block = 0;
    else if (strcmp(value, "block") == 0)
        *block = 1;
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

// 비밀번호가 들어 있는데 그룹, 다른 사용자도 읽을 수 있는 설정 파일이면 경고
static void check_secret_mode(FILE *fp, const char *path,
                              const struct eg_config *cfg)
{
    if (cfg->web_password[0] == '\0')
        return;

    struct stat st;
    if (fstat(fileno(fp), &st) == 0 && (st.st_mode & (S_IRWXG | S_IRWXO)))
        log_warn("config: %s contains web_password and is accessible by "
                 "other users (chmod 600 recommended)", path);
}
