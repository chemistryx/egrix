// LLM 전송 전 cmdline 비밀 정보 마스킹
#include "llm/mask.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define EG_MASK_TOKEN_LEN 1024
#define EG_RANDOM_MIN_LEN 32 // 이 길이 이상의 무작위 문자열은 키로 간주

static void mask_token(const char *tok, char *out, size_t size);
static int is_secret_name(const char *name, size_t len);
static int is_secret_flag(const char *tok);
static int mask_url_password(const char *tok, char *out, size_t size);
static int looks_like_key(const char *tok);
static void append(char *out, size_t size, const char *piece);


void mask_cmdline(const char *in, char *out, size_t size)
{
    char buf[EG_MASK_TOKEN_LEN * 4];
    snprintf(buf, sizeof(buf), "%s", in);
    out[0] = '\0';

    int mask_next = 0; // 직전 토큰이 값을 받는 비밀 옵션
    char *save = NULL;
    char *tok = strtok_r(buf, " ", &save);

    while (tok != NULL) {
        char masked[EG_MASK_TOKEN_LEN];

        if (mask_next) {
            snprintf(masked, sizeof(masked), "%s", EG_MASK);
            mask_next = 0;
        } else {
            mask_token(tok, masked, sizeof(masked));
            mask_next = is_secret_flag(tok);
        }

        if (out[0] != '\0')
            append(out, size, " ");
        append(out, size, masked);
        tok = strtok_r(NULL, " ", &save);
    }
}


// 토큰 하나 마스킹, 해당 없으면 그대로 복사
static void mask_token(const char *tok, char *out, size_t size)
{
    // --password=xxx, token=xxx
    const char *eq = strchr(tok, '=');
    if (eq != NULL && is_secret_name(tok, (size_t)(eq - tok))) {
        snprintf(out, size, "%.*s=%s", (int)(eq - tok), tok, EG_MASK);
        return;
    }

    // scheme://user:pass@host
    if (mask_url_password(tok, out, size))
        return;

    if (looks_like_key(tok)) {
        snprintf(out, size, "%s", EG_MASK);
        return;
    }

    snprintf(out, size, "%s", tok);
}

// 이름에 비밀 정보 단어 포함 여부 (대소문자 무시)
static int is_secret_name(const char *name, size_t len)
{
    static const char *const words[] = {
        "pass", "pwd", "secret", "token", "apikey", "api_key", "api-key",
        "auth", "cred", "private",
    };
    const size_t n_words = sizeof(words) / sizeof(words[0]);

    char lower[128];
    if (len >= sizeof(lower))
        len = sizeof(lower) - 1;
    for (size_t i = 0; i < len; i++)
        lower[i] = (char)tolower((unsigned char)name[i]);
    lower[len] = '\0';

    for (size_t i = 0; i < n_words; i++) {
        if (strstr(lower, words[i]) != NULL)
            return 1;
    }
    return 0;
}

// 다음 토큰이 비밀 값인 옵션 (--password xxx, Bearer xxx)
static int is_secret_flag(const char *tok)
{
    if (strcasecmp(tok, "bearer") == 0 || strcasecmp(tok, "basic") == 0)
        return 1;
    if (tok[0] != '-' || strchr(tok, '=') != NULL)
        return 0;

    while (*tok == '-')
        tok++;
    return is_secret_name(tok, strlen(tok));
}

// user:pass@ 부분이 있으면 마스킹 후 1
static int mask_url_password(const char *tok, char *out, size_t size)
{
    const char *scheme_end = strstr(tok, "://");
    if (scheme_end == NULL)
        return 0;

    const char *userinfo = scheme_end + 3;
    const char *at = strchr(userinfo, '@');
    const char *colon = strchr(userinfo, ':');
    if (at == NULL || colon == NULL || colon > at)
        return 0;

    // "scheme://user:" + "***" + "@host..."
    snprintf(out, size, "%.*s%s%s", (int)(colon + 1 - tok), tok, EG_MASK, at);
    return 1;
}

// 알려진 키 접두사 또는 경로가 아닌 긴 영숫자 문자열
static int looks_like_key(const char *tok)
{
    static const char *const prefixes[] = {
        "sk-", "ghp_", "gho_", "github_pat_", "xoxb-", "xoxp-", "AKIA",
    };
    const size_t n_prefixes = sizeof(prefixes) / sizeof(prefixes[0]);

    for (size_t i = 0; i < n_prefixes; i++) {
        if (strncmp(tok, prefixes[i], strlen(prefixes[i])) == 0)
            return 1;
    }

    size_t len = strlen(tok);
    if (len < EG_RANDOM_MIN_LEN || strchr(tok, '/') != NULL)
        return 0;

    int has_alpha = 0;
    int has_digit = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)tok[i];
        if (isalpha(ch))
            has_alpha = 1;
        else if (isdigit(ch))
            has_digit = 1;
        else if (ch != '-' && ch != '_' && ch != '+' && ch != '=')
            return 0; // 키에 쓰이지 않는 문자
    }
    return has_alpha && has_digit;
}

static void append(char *out, size_t size, const char *piece)
{
    size_t used = strlen(out);
    if (used + 1 >= size)
        return;
    snprintf(out + used, size - used, "%s", piece);
}
