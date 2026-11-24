#include "core/logger.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// ANSI 색상
#define EG_COLOR_RED "\033[1;31m"
#define EG_COLOR_YELLOW "\033[1;33m"
#define EG_COLOR_GREEN "\033[32m"
#define EG_COLOR_CYAN "\033[36m"
#define EG_COLOR_MAGENTA "\033[1;35m"
#define EG_COLOR_RESET "\033[0m"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static enum eg_log_level g_level = EG_LOG_INFO;

static void log_line(enum eg_log_level level, const char *fmt, va_list ap);
static void format_time(char *buf, size_t size);
static const char *level_name(enum eg_log_level level);
static const char *tag_color(const char *tag);
static int use_color(void);


void log_set_level(enum eg_log_level level)
{
    g_level = level;
}

int log_enabled(enum eg_log_level level)
{
    return level >= g_level;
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

void log_lock(void)
{
    pthread_mutex_lock(&g_lock);
}

void log_unlock(void)
{
    fflush(stdout);
    pthread_mutex_unlock(&g_lock);
}

void log_head(enum eg_log_level level)
{
    char ts[32];
    format_time(ts, sizeof(ts));

    printf("[%s]", ts);
    log_tag(level_name(level));
}

void log_tag(const char *tag)
{
    const char *color = use_color() ? tag_color(tag) : "";
    const char *reset = use_color() ? EG_COLOR_RESET : "";

    printf("[%s%s%s]", color, tag, reset);
}


static void log_line(enum eg_log_level level, const char *fmt, va_list ap)
{
    if (!log_enabled(level))
        return;

    log_lock();
    log_head(level);
    putchar(' ');
    vprintf(fmt, ap);
    putchar('\n');
    log_unlock();
}

// ISO 8601 로컬 시각 "2026-11-24T20:35:26"
static void format_time(char *buf, size_t size)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(buf, size, "%Y-%m-%dT%H:%M:%S", &tm);
}

static const char *level_name(enum eg_log_level level)
{
    static const char *const names[] = { "DEBUG", "INFO", "WARN", "ERROR" };
    return names[level];
}

static const char *tag_color(const char *tag)
{
    if (strcmp(tag, "BLOCK") == 0 || strcmp(tag, "ERROR") == 0)
        return EG_COLOR_RED;
    if (strcmp(tag, "REVIEW") == 0 || strcmp(tag, "WARN") == 0)
        return EG_COLOR_YELLOW;
    if (strcmp(tag, "ALLOW") == 0)
        return EG_COLOR_GREEN;
    if (strcmp(tag, "ACTION") == 0)
        return EG_COLOR_MAGENTA;
    if (strcmp(tag, "INFO") == 0 || strcmp(tag, "DEBUG") == 0)
        return ""; // 기본 색
    return EG_COLOR_CYAN; // PENDING 등
}

// 표준 출력이 터미널이면 1 (파일, 파이프 출력에는 색상 코드 제외)
static int use_color(void)
{
    static int cached = -1;
    if (cached < 0)
        cached = isatty(STDOUT_FILENO);
    return cached;
}
