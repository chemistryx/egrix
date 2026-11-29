#include "core/event.h"
#include "core/event_ring.h"
#include "core/logger.h"
#include "llm/mask.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define EG_LABEL_INDENT "  " // 상세 블록 필드 들여쓰기
#define EG_LABEL_WIDTH 9 // "  " 이후 라벨 칸 너비 ("signals" + 공백 2)
// 링 버퍼 기록 기준 레벨, 화면 출력 log_level과 별개
#define EG_RECORD_MIN_LEVEL EG_LOG_INFO

static enum eg_log_level judgement_level(const struct eg_judgement *j);
static void record(enum eg_log_level level, const char *tag,
                   const struct eg_conn *c, const struct eg_proc_info *pi,
                   const struct eg_judgement *j, const char *msg,
                   const char *msg_ko);
static void print_detail(enum eg_log_level level, const struct eg_conn *c,
                         const struct eg_proc_info *pi,
                         const struct eg_judgement *j);
static void print_line_head(enum eg_log_level level, const char *tag,
                            const struct eg_conn *c,
                            const struct eg_proc_info *pi);
static void print_judge_summary(const struct eg_judgement *j);
static void print_field(const char *label, const char *value);
static void print_chain_field(const struct eg_proc_info *pi);


void event_brief(enum eg_log_level level, const char *tag,
                 const struct eg_conn *c, const struct eg_proc_info *pi,
                 const char *msg, const char *msg_ko)
{
    record(level, tag, c, pi, NULL, msg, msg_ko);
    if (!log_enabled(level))
        return;

    log_lock();
    print_line_head(level, tag, c, pi);
    log_printf("%s\n", msg);
    log_unlock();
}

void event_judgement(const struct eg_conn *c, const struct eg_proc_info *pi,
                     const struct eg_judgement *j)
{
    enum eg_log_level level = judgement_level(j);
    record(level, eg_verdict_str(j->verdict), c, pi, j, NULL, NULL);
    if (!log_enabled(level))
        return;

    // BLOCK, REVIEW는 항상 상세 블록, ALLOW는 DEBUG 레벨에서만 상세 블록
    if (j->verdict != EG_VERDICT_ALLOW || log_enabled(EG_LOG_DEBUG)) {
        print_detail(level, c, pi, j);
        return;
    }

    log_lock();
    print_line_head(level, "ALLOW", c, pi);
    print_judge_summary(j);
    log_unlock();
}

void event_action(const struct eg_conn *c, const struct eg_proc_info *pi,
                  const char *msg, const char *msg_ko)
{
    event_brief(EG_LOG_WARN, "ACTION", c, pi, msg, msg_ko);
}

void event_note(enum eg_log_level level, const char *tag, const char *process,
                int pid, const char *remote, const char *fmt, ...)
{
    if (!log_enabled(level))
        return;

    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    log_lock();
    log_head(level);
    log_tag(tag);
    log_printf(" %s(%d) -> %s | %s\n", process, pid, remote, msg);
    log_unlock();
}


/**
 * BLOCK, REVIEW는 사람이 확인할 알림 (WARN)
 * 새 LLM 판정, 사용자 결정, 시간 초과 결정의 ALLOW는 INFO
 * 캐시 등 이미 출력한 판정의 반복은 DEBUG
 */
static enum eg_log_level judgement_level(const struct eg_judgement *j)
{
    if (j->verdict != EG_VERDICT_ALLOW)
        return EG_LOG_WARN;
    if (strcmp(j->source, "LLM") == 0 || strcmp(j->source, "user") == 0 ||
        strcmp(j->source, "timeout") == 0)
        return EG_LOG_INFO;
    return EG_LOG_DEBUG;
}

// 기록 기준 레벨 이상이면 대시보드용 링 버퍼에 보관
static void record(enum eg_log_level level, const char *tag,
                   const struct eg_conn *c, const struct eg_proc_info *pi,
                   const struct eg_judgement *j, const char *msg,
                   const char *msg_ko)
{
    if (level >= EG_RECORD_MIN_LEVEL)
        event_ring_push(level, tag, c, pi, j, msg, msg_ko);
}

// 요약 줄과 필드 줄 (exe, user, cmdline, parent, cwd, signals, reason)
static void print_detail(enum eg_log_level level, const struct eg_conn *c,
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

    // 블록 전체를 한 번의 잠금 안에서 출력 (다른 스레드 출력 끼어들기 방지)
    log_lock();
    print_line_head(level, eg_verdict_str(j->verdict), c, pi);
    print_judge_summary(j);
    print_field("exe", exe);
    print_field("user", pi->user);
    print_field("cmdline", cmdline);
    print_chain_field(pi);
    print_field("cwd", pi->cwd[0] ? pi->cwd : "?");
    if (j->signal_count > 0) {
        char signals[EG_MAX_SIGNALS * (EG_SIGNAL_LEN + 2)];
        judgement_join_signals(j, signals, sizeof(signals));
        print_field("signals", signals);
    }
    print_field("reason", j->reason);
    log_unlock();
}

// "[2026-11-24T15:59:50][INFO][ALLOW] claude(4398) -> 34.149.66.165:443 | "
static void print_line_head(enum eg_log_level level, const char *tag,
                            const struct eg_conn *c,
                            const struct eg_proc_info *pi)
{
    char remote[INET6_ADDRSTRLEN + 8];
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));

    log_head(level);
    log_tag(tag);
    log_printf(" %s(%d) -> %s | ", proc_name(pi->exe, pi->comm), (int)pi->pid,
               remote);
}

/**
 * "LLM conf=0.92 type=c2", "rule type=reverse_shell",
 * "LLM conf=0.72 type=unknown (low-confidence block)"
 */
static void print_judge_summary(const struct eg_judgement *j)
{
    log_printf("%s", j->source);
    if (strncmp(j->source, "LLM", 3) == 0)
        log_printf(" conf=%.2f", j->confidence);
    if (j->category[0] != '\0')
        log_printf(" type=%s", j->category);
    if (j->downgraded)
        log_printf(" (low-confidence block)");
    log_printf("\n");
}

/**
 * "  label    value" 형식, EG_LOG_WIDTH 초과 시 단어 단위 줄바꿈
 * 이어지는 줄은 값 시작 위치에 맞춰 들여쓰기
 */
static void print_field(const char *label, const char *value)
{
    const int indent = (int)strlen(EG_LABEL_INDENT) + EG_LABEL_WIDTH;
    log_printf("%s%-*s", EG_LABEL_INDENT, EG_LABEL_WIDTH, label);

    int col = indent;
    const char *p = value;
    while (*p != '\0') {
        size_t word = strcspn(p, " ");
        int at_line_start = (col == indent);

        if (!at_line_start && col + 1 + (int)word > EG_LOG_WIDTH) {
            log_printf("\n%*s", indent, "");
            col = indent;
            at_line_start = 1;
        }
        if (!at_line_start) {
            log_printf(" ");
            col++;
        }

        log_printf("%.*s", (int)word, p);
        col += (int)word;
        p += word;
        while (*p == ' ')
            p++;
    }
    log_printf("\n");
}

// "  parent   bash <- sshd <- sshd"
static void print_chain_field(const struct eg_proc_info *pi)
{
    char chain[EG_MAX_CHAIN * (EG_CHAIN_NAME_LEN + 4)];
    chain[0] = '\0';

    for (int i = 0; i < pi->chain_len; i++) {
        size_t used = strlen(chain);
        snprintf(chain + used, sizeof(chain) - used, "%s%s",
                 (i > 0) ? " <- " : "", pi->chain[i]);
    }
    print_field("parent", chain[0] ? chain : "-");
}
