#include "core/crash.h"
#include "core/logger.h"

#include <signal.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EG_CRASH_LINE_LEN 128

static const int FATAL_SIGNALS[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT };
#define EG_N_FATAL (sizeof(FATAL_SIGNALS) / sizeof(FATAL_SIGNALS[0]))

static struct sigaction g_old[EG_N_FATAL]; // 설치 전 동작
static long g_utc_offset; // 로컬 시각 - UTC (초)

static void on_fatal(int sig);
static int signal_index(int sig);
static const char *fatal_name(int sig);
static size_t format_line(int sig, char *buf);
static char *put_time(char *p);
static void days_to_date(long days, int *year, int *month, int *day);
static char *put_num(char *p, long v, int width);
static char *put_str(char *p, const char *s);


void crash_handler_install(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    g_utc_offset = tm.tm_gmtoff;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_fatal;
    sigemptyset(&sa.sa_mask);

    for (size_t i = 0; i < EG_N_FATAL; i++)
        sigaction(FATAL_SIGNALS[i], &sa, &g_old[i]);
}


// 한 줄 기록 후 설치 전 동작으로 되돌리고 같은 시그널 재발생
static void on_fatal(int sig)
{
    char line[EG_CRASH_LINE_LEN];
    size_t len = format_line(sig, line);

    // 쓰기에 실패해도 할 수 있는 일이 없으므로 결과 무시
    ssize_t ignored = write(STDOUT_FILENO, line, len);
    int fd = log_fd();
    if (fd >= 0)
        ignored = write(fd, line, len);
    (void)ignored;

    int i = signal_index(sig);
    if (i >= 0)
        sigaction(sig, &g_old[i], NULL);
    raise(sig); // 핸들러가 끝나면 설치 전 동작으로 처리
}

static int signal_index(int sig)
{
    for (size_t i = 0; i < EG_N_FATAL; i++) {
        if (FATAL_SIGNALS[i] == sig)
            return (int)i;
    }
    return -1;
}

static const char *fatal_name(int sig)
{
    if (sig == SIGSEGV)
        return "SIGSEGV";
    if (sig == SIGBUS)
        return "SIGBUS";
    if (sig == SIGFPE)
        return "SIGFPE";
    if (sig == SIGILL)
        return "SIGILL";
    return "SIGABRT";
}

// "[2026-11-25T13:20:41][ERROR] fatal signal SIGSEGV, exiting\n", 길이 반환
static size_t format_line(int sig, char *buf)
{
    char *p = buf;
    p = put_str(p, "[");
    p = put_time(p);
    p = put_str(p, "][ERROR] fatal signal ");
    p = put_str(p, fatal_name(sig));
    p = put_str(p, ", exiting\n");
    return (size_t)(p - buf);
}

// 로컬 시각 "2026-11-25T13:20:41", localtime_r 대신 정수 계산만 사용
static char *put_time(char *p)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    long t = (long)ts.tv_sec + g_utc_offset;

    long days = t / 86400;
    long secs = t % 86400;
    int year, month, day;
    days_to_date(days, &year, &month, &day);

    p = put_num(p, year, 4);
    p = put_str(p, "-");
    p = put_num(p, month, 2);
    p = put_str(p, "-");
    p = put_num(p, day, 2);
    p = put_str(p, "T");
    p = put_num(p, secs / 3600, 2);
    p = put_str(p, ":");
    p = put_num(p, secs / 60 % 60, 2);
    p = put_str(p, ":");
    return put_num(p, secs % 60, 2);
}

/**
 * 1970-01-01부터의 일수 -> 연, 월, 일 (그레고리력)
 * 3월을 한 해의 시작으로 보고 400년 주기(146097일)로 나누는 계산,
 * 윤일(2월 29일)이 해의 마지막에 오므로 윤년 처리가 단순해짐
 */
static void days_to_date(long days, int *year, int *month, int *day)
{
    long z = days + 719468; // 0000-03-01 기준 일수
    long era = z / 146097; // 400년 주기 번호 (1970년 이후라 음수 없음)
    long doe = z - era * 146097; // 주기 안의 일수 [0, 146096]
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100); // 3월 1일부터 일수
    long mp = (5 * doy + 2) / 153; // 3월이 0인 월 번호

    long y = yoe + era * 400;
    long m = mp + 3;
    if (mp >= 10) {
        m = mp - 9; // 1월, 2월은 다음 해
        y++;
    }

    *year = (int)y;
    *month = (int)m;
    *day = (int)(doy - (153 * mp + 2) / 5 + 1);
}

// 0 이상의 정수 v를 width자리 숫자로 기록 (앞자리 0 채움)
static char *put_num(char *p, long v, int width)
{
    for (int i = width - 1; i >= 0; i--) {
        p[i] = (char)('0' + v % 10);
        v /= 10;
    }
    return p + width;
}

static char *put_str(char *p, const char *s)
{
    while (*s != '\0')
        *p++ = *s++;
    return p;
}
