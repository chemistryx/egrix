#include "core/logger.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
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
static FILE *g_file; // 로그 파일, 미설정 시 NULL

static void log_line(enum eg_log_level level, const char *fmt, va_list ap);
static void log_vprintf(const char *fmt, va_list ap);
static int make_parent_dir(const char *path);
static void format_time(char *buf, size_t size);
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
    log_unlock();
    return 0;
}

void log_close_file(void)
{
    log_lock();
    if (g_file != NULL) {
        fclose(g_file);
        g_file = NULL;
    }
    log_unlock();
}

void log_lock(void)
{
    pthread_mutex_lock(&g_lock);
}

void log_unlock(void)
{
    fflush(stdout);
    if (g_file != NULL)
        fflush(g_file);
    pthread_mutex_unlock(&g_lock);
}

void log_head(enum eg_log_level level)
{
    char ts[32];
    format_time(ts, sizeof(ts));

    log_printf("[%s]", ts);
    log_tag(log_level_name(level));
}

void log_tag(const char *tag)
{
    // 색상 코드는 터미널에만, 파일에는 태그만 기록
    if (use_color())
        printf("[%s%s%s]", tag_color(tag), tag, EG_COLOR_RESET);
    else
        printf("[%s]", tag);

    if (g_file != NULL)
        fprintf(g_file, "[%s]", tag);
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
    log_printf(" ");
    log_vprintf(fmt, ap);
    log_printf("\n");
    log_unlock();
}

static void log_vprintf(const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    vprintf(fmt, ap);
    if (g_file != NULL)
        vfprintf(g_file, fmt, copy);
    va_end(copy);
}

// path의 상위 디렉터리가 없으면 생성 (한 단계만), 이미 있으면 0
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
