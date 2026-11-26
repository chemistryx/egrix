#include "web/auth.h"
#include "core/logger.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EG_AUTH_TOKEN_BYTES 32

struct session {
    char token[EG_AUTH_TOKEN_LEN]; // 빈 문자열이면 빈 칸
    long last_used; // 단조 시계 초
};

static char g_user[EG_AUTH_FIELD_LEN];
static char g_password[EG_AUTH_FIELD_LEN];
static int g_enabled;
static struct session g_sessions[EG_AUTH_MAX_SESSIONS];
static int g_fails; // 연속 실패 수
static long g_locked_until; // 단조 시계 초, 이 시각까지 로그인 거부

static int equal_const_time(const char *stored, const char *input);
static void copy_padded(char *out, const char *in);
static struct session *find_session(const char *token);
static struct session *free_session(void);
static int make_token(char *token);
static int same_token(const char *a, const char *b);
static long now_sec(void);


void auth_init(const char *user, const char *password)
{
    copy_padded(g_user, user);
    copy_padded(g_password, password);
    g_enabled = (user[0] != '\0' && password[0] != '\0');
}

int auth_enabled(void)
{
    return g_enabled;
}

const char *auth_user(void)
{
    return g_user;
}

int auth_check(const char *user, const char *password)
{
    if (!g_enabled)
        return 0;

    int user_ok = equal_const_time(g_user, user);
    int password_ok = equal_const_time(g_password, password);
    return user_ok & password_ok;
}

enum eg_login_result auth_login(const char *user, const char *password,
                                char *token)
{
    long now = now_sec();
    if (now < g_locked_until)
        return EG_LOGIN_LOCKED;

    if (!auth_check(user, password)) {
        g_fails++;
        if (g_fails >= EG_AUTH_MAX_FAILS) {
            g_locked_until = now + EG_AUTH_LOCK_SEC;
            g_fails = 0;
            log_warn("web: %d failed logins, login locked for %ds",
                     EG_AUTH_MAX_FAILS, EG_AUTH_LOCK_SEC);
        }
        return EG_LOGIN_FAIL;
    }
    g_fails = 0;

    if (make_token(token) < 0)
        return EG_LOGIN_FAIL;

    struct session *s = free_session();
    snprintf(s->token, sizeof(s->token), "%s", token);
    s->last_used = now;
    return EG_LOGIN_OK;
}

int auth_session_valid(const char *token)
{
    struct session *s = find_session(token);
    if (s == NULL)
        return 0;

    s->last_used = now_sec();
    return 1;
}

void auth_logout(const char *token)
{
    struct session *s = find_session(token);
    if (s != NULL)
        explicit_bzero(s, sizeof(*s));
}

void auth_cleanup(void)
{
    explicit_bzero(g_user, sizeof(g_user));
    explicit_bzero(g_password, sizeof(g_password));
    explicit_bzero(g_sessions, sizeof(g_sessions));
    g_enabled = 0;
}


// 고정 크기 버퍼 전체를 끝까지 비교 (상수 시간)
static int equal_const_time(const char *stored, const char *input)
{
    char padded[EG_AUTH_FIELD_LEN];
    copy_padded(padded, input);

    unsigned char diff = 0;
    for (size_t i = 0; i < EG_AUTH_FIELD_LEN; i++)
        diff |= (unsigned char)(stored[i] ^ padded[i]);

    // 버퍼보다 긴 입력은 불일치
    if (strlen(input) >= EG_AUTH_FIELD_LEN)
        diff |= 1;

    explicit_bzero(padded, sizeof(padded));
    return diff == 0;
}

// in을 out(EG_AUTH_FIELD_LEN)에 복사하고 남은 칸은 0으로 채움, 넘치면 잘림
static void copy_padded(char *out, const char *in)
{
    memset(out, 0, EG_AUTH_FIELD_LEN);
    size_t len = strnlen(in, EG_AUTH_FIELD_LEN - 1);
    memcpy(out, in, len);
}

// 만료되지 않은 같은 토큰의 세션, 없으면 NULL (만료된 칸은 비움)
static struct session *find_session(const char *token)
{
    if (token[0] == '\0')
        return NULL;

    long now = now_sec();
    for (int i = 0; i < EG_AUTH_MAX_SESSIONS; i++) {
        struct session *s = &g_sessions[i];
        if (s->token[0] == '\0')
            continue;
        if (now - s->last_used > EG_AUTH_SESSION_SEC) {
            explicit_bzero(s, sizeof(*s));
            continue;
        }
        if (same_token(s->token, token))
            return s;
    }
    return NULL;
}

// 빈 칸, 없으면 가장 오래 쓰지 않은 칸
static struct session *free_session(void)
{
    struct session *oldest = &g_sessions[0];
    for (int i = 0; i < EG_AUTH_MAX_SESSIONS; i++) {
        if (g_sessions[i].token[0] == '\0')
            return &g_sessions[i];
        if (g_sessions[i].last_used < oldest->last_used)
            oldest = &g_sessions[i];
    }
    return oldest;
}

// /dev/urandom의 32바이트를 16진수 64자로 token에 저장, 실패 시 -1
static int make_token(char *token)
{
    unsigned char raw[EG_AUTH_TOKEN_BYTES];
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        log_error("web: cannot open /dev/urandom");
        return -1;
    }

    ssize_t n = read(fd, raw, sizeof(raw));
    close(fd);
    if (n != (ssize_t)sizeof(raw)) {
        log_error("web: cannot read /dev/urandom");
        return -1;
    }

    for (int i = 0; i < EG_AUTH_TOKEN_BYTES; i++)
        snprintf(token + i * 2, 3, "%02x", raw[i]);
    explicit_bzero(raw, sizeof(raw));
    return 0;
}

// 길이가 같은 두 토큰을 끝까지 비교 (상수 시간)
static int same_token(const char *a, const char *b)
{
    if (strlen(b) != EG_AUTH_TOKEN_LEN - 1)
        return 0;

    unsigned char diff = 0;
    for (int i = 0; i < EG_AUTH_TOKEN_LEN - 1; i++)
        diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

static long now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec;
}
