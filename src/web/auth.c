#include "web/auth.h"

#include <string.h>

static char g_user[EG_AUTH_FIELD_LEN];
static char g_password[EG_AUTH_FIELD_LEN];
static int g_enabled;

static int equal_const_time(const char *stored, const char *input);
static void copy_padded(char *out, const char *in);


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

int auth_check(const char *user, const char *password)
{
    if (!g_enabled)
        return 0;

    int user_ok = equal_const_time(g_user, user);
    int password_ok = equal_const_time(g_password, password);
    return user_ok & password_ok;
}

void auth_cleanup(void)
{
    explicit_bzero(g_user, sizeof(g_user));
    explicit_bzero(g_password, sizeof(g_password));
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
