// 판정, 대응 이벤트 출력
#include "core/event.h"
#include "llm/mask.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define EG_TAG_WIDTH 7 // 가장 긴 태그 "PENDING", 프로세스 시작 위치 정렬용
#define EG_LABEL_INDENT "  " // 상세 블록 필드 들여쓰기
#define EG_LABEL_WIDTH 9 // "  " 이후 라벨 칸 너비 ("signals" + 공백 2)

// ANSI 색상
#define EG_COLOR_RED "\033[1;31m"
#define EG_COLOR_YELLOW "\033[1;33m"
#define EG_COLOR_GREEN "\033[32m"
#define EG_COLOR_CYAN "\033[36m"
#define EG_COLOR_MAGENTA "\033[1;35m"
#define EG_COLOR_RESET "\033[0m"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_verbose;

static void print_detail(const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         const struct eg_judgement *j);
static void print_line_head(const char *tag, const struct eg_conn *c,
                            const struct eg_proc_info *pi);
static void print_judge_summary(const struct eg_judgement *j);
static void print_field(const char *label, const char *value);
static void print_chain_field(const struct eg_proc_info *pi);
static const char *tag_color(const char *tag);
static int use_color(void);


void event_brief(const char *tag, const struct eg_conn *c,
                 const struct eg_proc_info *pi, const char *msg)
{
    pthread_mutex_lock(&g_lock);
    print_line_head(tag, c, pi);
    printf("%s\n", msg);
    fflush(stdout);
    pthread_mutex_unlock(&g_lock);
}

void event_set_verbose(int verbose)
{
    g_verbose = verbose;
}

void event_judgement(const struct eg_conn *c, const struct eg_proc_info *pi,
                     const struct eg_judgement *j)
{
    if (j->verdict != EG_VERDICT_ALLOW || g_verbose) {
        print_detail(c, pi, j);
        return;
    }

    pthread_mutex_lock(&g_lock);
    print_line_head("ALLOW", c, pi);
    print_judge_summary(j);
    fflush(stdout);
    pthread_mutex_unlock(&g_lock);
}

void event_action(const struct eg_conn *c, const struct eg_proc_info *pi,
                  const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    event_brief("ACTION", c, pi, msg);
}


// 요약 줄과 필드 줄 (exe, user, cmdline, parent, cwd, signals, reason)
static void print_detail(const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         const struct eg_judgement *j)
{
    char exe[PATH_MAX + 16];
    snprintf(exe, sizeof(exe), "%s%s", pi->exe[0] ? pi->exe : "?",
             pi->exe_deleted ? " [DELETED]" : "");

    // 로그도 외부(대시보드)로 나갈 수 있으므로 마스킹 후 길이 제한
    char cmdline[EG_CMDLINE_LEN];
    mask_cmdline(pi->cmdline, cmdline, sizeof(cmdline));
    if (strlen(cmdline) > EG_LOG_CMDLINE_MAX)
        strcpy(cmdline + EG_LOG_CMDLINE_MAX - 3, "...");

    pthread_mutex_lock(&g_lock);
    print_line_head(eg_verdict_str(j->verdict), c, pi);
    print_judge_summary(j);
    print_field("exe", exe);
    print_field("user", pi->user);
    print_field("cmdline", cmdline);
    print_chain_field(pi);
    print_field("cwd", pi->cwd[0] ? pi->cwd : "?");
    if (j->signals[0] != '\0')
        print_field("signals", j->signals);
    print_field("reason", j->reason);
    fflush(stdout);
    pthread_mutex_unlock(&g_lock);
}

/**
 * "[2026-11-24 15:59:50] [ALLOW]   claude(4398) -> 34.149.66.165:443 | "
 * 태그 뒤 공백으로 프로세스 시작 위치 정렬, 색상은 태그에만 적용
 */
static void print_line_head(const char *tag, const struct eg_conn *c,
                            const struct eg_proc_info *pi)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);

    const char *color = use_color() ? tag_color(tag) : "";
    const char *reset = use_color() ? EG_COLOR_RESET : "";
    int pad = EG_TAG_WIDTH - (int)strlen(tag);
    if (pad < 0)
        pad = 0;

    char remote[INET6_ADDRSTRLEN + 8];
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));

    printf("[%s] [%s%s%s]%*s %s(%d) -> %s | ", ts, color, tag, reset, pad, "",
           pi->comm, (int)pi->pid, remote);
}

/**
 * "LLM conf=0.92 type=c2", "rule type=reverse_shell",
 * "LLM conf=0.72 type=unknown (low-confidence block)"
 */
static void print_judge_summary(const struct eg_judgement *j)
{
    printf("%s", j->source);
    if (strcmp(j->source, "rule") != 0)
        printf(" conf=%.2f", j->confidence);
    if (j->category[0] != '\0')
        printf(" type=%s", j->category);
    if (j->downgraded)
        printf(" (low-confidence block)");
    putchar('\n');
}

/**
 * "  label    value" 형식, EG_LOG_WIDTH 초과 시 단어 단위 줄바꿈
 * 이어지는 줄은 값 시작 위치에 맞춰 들여쓰기
 */
static void print_field(const char *label, const char *value)
{
    const int indent = (int)strlen(EG_LABEL_INDENT) + EG_LABEL_WIDTH;
    printf("%s%-*s", EG_LABEL_INDENT, EG_LABEL_WIDTH, label);

    int col = indent;
    const char *p = value;
    while (*p != '\0') {
        size_t word = strcspn(p, " ");
        int at_line_start = (col == indent);

        if (!at_line_start && col + 1 + (int)word > EG_LOG_WIDTH) {
            printf("\n%*s", indent, "");
            col = indent;
            at_line_start = 1;
        }
        if (!at_line_start) {
            putchar(' ');
            col++;
        }

        printf("%.*s", (int)word, p);
        col += (int)word;
        p += word;
        while (*p == ' ')
            p++;
    }
    putchar('\n');
}

// "  parent   bash <- sshd <- sshd"
static void print_chain_field(const struct eg_proc_info *pi)
{
    char chain[EG_MAX_CHAIN * (EG_COMM_LEN + 4)];
    chain[0] = '\0';

    for (int i = 0; i < pi->chain_len; i++) {
        size_t used = strlen(chain);
        snprintf(chain + used, sizeof(chain) - used, "%s%s",
                 (i > 0) ? " <- " : "", pi->chain[i]);
    }
    print_field("parent", chain[0] ? chain : "-");
}

static const char *tag_color(const char *tag)
{
    if (strcmp(tag, "BLOCK") == 0 || strcmp(tag, "ERROR") == 0)
        return EG_COLOR_RED;
    if (strcmp(tag, "REVIEW") == 0)
        return EG_COLOR_YELLOW;
    if (strcmp(tag, "ALLOW") == 0)
        return EG_COLOR_GREEN;
    if (strcmp(tag, "ACTION") == 0)
        return EG_COLOR_MAGENTA;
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
