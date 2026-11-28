#include "core/logger.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

// 레벨 색: 줄 전체와 레벨 태그 (38;5;N은 256색)
#define EG_LEVEL_DEBUG "\033[38;5;244m"
#define EG_LEVEL_WARN "\033[38;5;173m"
#define EG_LEVEL_ERROR "\033[38;5;167m"

// 이벤트 태그 색, 레벨 색과 겹치지 않는 색만 사용
#define EG_TAG_BLOCK "\033[38;5;204m"
#define EG_TAG_REVIEW "\033[38;5;221m"
#define EG_TAG_ACTION "\033[38;5;141m"
#define EG_TAG_ALLOW "\033[38;5;114m"
#define EG_TAG_PENDING "\033[38;5;74m"
#define EG_TAG_INCIDENT "\033[38;5;117m"
#define EG_COLOR_RESET "\033[0m"

#define EG_SYSLOG_IDENT "egrixd"
#define EG_SYSLOG_LINE_MAX 2048 // syslog 한 줄 최대 길이, 초과분은 잘림

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static enum eg_log_level g_level = EG_LOG_INFO;
static FILE *g_file; // 로그 파일, 미설정 시 NULL
static volatile int g_file_fd = -1; // g_file의 fd, 시그널 핸들러용
static int g_syslog; // syslog 기록 여부
static char g_sys_line[EG_SYSLOG_LINE_MAX]; // 줄바꿈 전까지 모은 syslog 줄
static size_t g_sys_len;
static int g_sys_priority = LOG_INFO; // 현재 줄의 syslog 우선순위
static const char *g_line_color = ""; // 현재 출력 중인 줄의 색, 없으면 ""

static void log_line(enum eg_log_level level, const char *fmt, va_list ap);
static void log_vprintf(const char *fmt, va_list ap);
static void console_printf(const char *fmt, ...)
    __attribute__((format(printf, 1, 2)));
static void console_vprintf(const char *fmt, va_list ap);
static void console_tag(const char *tag);
static void syslog_printf(const char *fmt, ...)
    __attribute__((format(printf, 1, 2)));
static void syslog_append(const char *fmt, va_list ap);
static int syslog_priority(enum eg_log_level level);
static int make_parent_dir(const char *path);
static void format_time(char *buf, size_t size);
static const char *tag_color(const char *tag);
static const char *line_color(enum eg_log_level level);
static int use_color(void);


void log_set_level(enum eg_log_level level)
{
    g_level = level;
}

int log_enabled(enum eg_log_level level)
{
    return level >= g_level;
}

const char *log_level_name(enum eg_log_level level)
{
    static const char *const names[] = { "DEBUG", "INFO", "WARN", "ERROR" };
    return names[level];
}

int log_parse_level(const char *name, enum eg_log_level *out)
{
    static const char *const names[] = { "debug", "info", "warn", "error" };

    for (int i = 0; i < 4; i++) {
        if (strcmp(name, names[i]) == 0) {
            *out = (enum eg_log_level)i;
            return 0;
        }
    }
    return -1;
}

void log_debug(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    log_line(EG_LOG_DEBUG, fmt, ap);
    va_end(ap);
}

void log_info(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    log_line(EG_LOG_INFO, fmt, ap);
    va_end(ap);
}

void log_warn(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    log_line(EG_LOG_WARN, fmt, ap);
    va_end(ap);
}

void log_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    log_line(EG_LOG_ERROR, fmt, ap);
    va_end(ap);
}

int log_open_file(const char *path)
{
    if (make_parent_dir(path) < 0)
        return -1;

    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0640);
    if (fd < 0)
        return -1;

    FILE *fp = fdopen(fd, "a");
    if (fp == NULL) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }

    log_lock();
    g_file = fp;
    g_file_fd = fd;
    log_unlock();
    return 0;
}

void log_close_file(void)
{
    log_lock();
    if (g_file != NULL) {
        g_file_fd = -1;
        fclose(g_file);
        g_file = NULL;
    }
    log_unlock();
}

int log_fd(void)
{
    return g_file_fd;
}

void log_open_syslog(void)
{
    openlog(EG_SYSLOG_IDENT, LOG_PID | LOG_NDELAY, LOG_DAEMON);
    log_lock();
    g_syslog = 1;
    log_unlock();
}

void log_close_syslog(void)
{
    log_lock();
    if (g_syslog) {
        closelog();
        g_syslog = 0;
    }
    log_unlock();
}

void log_lock(void)
{
    pthread_mutex_lock(&g_lock);
}

void log_unlock(void)
{
    if (g_line_color[0] != '\0') {
        printf("%s", EG_COLOR_RESET);
        g_line_color = "";
    }
    fflush(stdout);
    if (g_file != NULL)
        fflush(g_file);
    pthread_mutex_unlock(&g_lock);
}

void log_head(enum eg_log_level level)
{
    char ts[32];
    format_time(ts, sizeof(ts));

    // DEBUG, WARN, ERROR는 log_unlock까지 이어지는 모든 줄에 색 적용 (터미널만)
    g_line_color = use_color() ? line_color(level) : "";
    printf("%s", g_line_color);

    // syslog는 자체 시각과 우선순위를 기록하므로 화면과 파일에만 출력
    console_printf("[%s]", ts);
    console_tag(log_level_name(level));
    g_sys_priority = syslog_priority(level);
}

void log_tag(const char *tag)
{
    console_tag(tag);
    syslog_printf("[%s]", tag);
}

void log_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    log_vprintf(fmt, ap);
    va_end(ap);
}


static void log_line(enum eg_log_level level, const char *fmt, va_list ap)
{
    if (!log_enabled(level))
        return;

    log_lock();
    log_head(level);
    console_printf(" "); // syslog 줄은 메시지부터 시작
    log_vprintf(fmt, ap);
    log_printf("\n");
    log_unlock();
}

// 화면, 로그 파일, syslog 모두에 출력
static void log_vprintf(const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    console_vprintf(fmt, ap);
    syslog_append(fmt, copy);
    va_end(copy);
}

static void console_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    console_vprintf(fmt, ap);
    va_end(ap);
}

// 화면과 로그 파일에 출력
static void console_vprintf(const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    vprintf(fmt, ap);
    if (g_file != NULL)
        vfprintf(g_file, fmt, copy);
    va_end(copy);
}

// 색상 코드는 터미널에만, 파일에는 태그만 기록
static void console_tag(const char *tag)
{
    // 태그 색이 끝나면 줄 색을 다시 적용
    if (use_color())
        printf("[%s%s%s%s]", tag_color(tag), tag, EG_COLOR_RESET,
               g_line_color);
    else
        printf("[%s]", tag);

    if (g_file != NULL)
        fprintf(g_file, "[%s]", tag);
}

static void syslog_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    syslog_append(fmt, ap);
    va_end(ap);
}

// 줄바꿈 전까지 모았다가 줄바꿈마다 syslog 메시지 하나로 전송
static void syslog_append(const char *fmt, va_list ap)
{
    if (!g_syslog)
        return;

    char text[EG_SYSLOG_LINE_MAX];
    vsnprintf(text, sizeof(text), fmt, ap);

    for (const char *p = text; *p != '\0'; p++) {
        if (*p == '\n') {
            g_sys_line[g_sys_len] = '\0';
            syslog(g_sys_priority, "%s", g_sys_line);
            g_sys_len = 0;
            continue;
        }
        if (g_sys_len < sizeof(g_sys_line) - 1)
            g_sys_line[g_sys_len++] = *p;
    }
}

static int syslog_priority(enum eg_log_level level)
{
    if (level == EG_LOG_DEBUG)
        return LOG_DEBUG;
    if (level == EG_LOG_INFO)
        return LOG_INFO;
    if (level == EG_LOG_WARN)
        return LOG_WARNING;
    return LOG_ERR;
}

// path의 바로 위 디렉터리가 없으면 생성 (그 위는 생성하지 않음), 이미 있으면 0
static int make_parent_dir(const char *path)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", path);

    char *slash = strrchr(dir, '/');
    if (slash == NULL || slash == dir)
        return 0; // 현재 디렉터리나 / 바로 아래 파일
    *slash = '\0';

    if (mkdir(dir, 0750) < 0 && errno != EEXIST)
        return -1;
    return 0;
}

// ISO 8601 로컬 시각 "2026-11-24T20:35:26"
static void format_time(char *buf, size_t size)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, size, "%Y-%m-%dT%H:%M:%S", &tm);
}


static const char *tag_color(const char *tag)
{
    if (strcmp(tag, "BLOCK") == 0)
        return EG_TAG_BLOCK;
    if (strcmp(tag, "REVIEW") == 0)
        return EG_TAG_REVIEW;
    if (strcmp(tag, "ACTION") == 0)
        return EG_TAG_ACTION;
    if (strcmp(tag, "INCIDENT") == 0)
        return EG_TAG_INCIDENT;
    if (strcmp(tag, "ALLOW") == 0)
        return EG_TAG_ALLOW;
    if (strcmp(tag, "PENDING") == 0)
        return EG_TAG_PENDING;
    return ""; // 레벨 태그 등은 줄 색 그대로
}

static const char *line_color(enum eg_log_level level)
{
    if (level == EG_LOG_ERROR)
        return EG_LEVEL_ERROR;
    if (level == EG_LOG_WARN)
        return EG_LEVEL_WARN;
    if (level == EG_LOG_DEBUG)
        return EG_LEVEL_DEBUG;
    return ""; // INFO는 기본 색
}

// 표준 출력이 터미널이면 1 (파일, 파이프 출력에는 색상 코드 제외)
static int use_color(void)
{
    static int cached = -1;
    if (cached < 0)
        cached = isatty(STDOUT_FILENO);
    return cached;
}
