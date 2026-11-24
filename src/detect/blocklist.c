// LLM이 차단한 프로그램 목록
#include "detect/blocklist.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

struct blocklist_entry {
    int used;
    char exe[PATH_MAX];
    char cmdline[EG_CMDLINE_LEN];
    struct eg_judgement judgement;
    time_t expires;
};

static struct blocklist_entry g_entries[EG_BLOCKLIST_SIZE];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int is_live(const struct blocklist_entry *e, time_t now);
static int matches(const struct blocklist_entry *e,
                   const struct eg_proc_info *pi);
static int free_or_earliest_index(time_t now);


void blocklist_add(const struct eg_proc_info *pi, const struct eg_judgement *j,
                   int ttl)
{
    if (pi->exe[0] == '\0')
        return; // exe를 읽지 못한 프로세스는 식별 불가

    time_t now = time(NULL);
    pthread_mutex_lock(&g_lock);

    struct blocklist_entry *e = &g_entries[free_or_earliest_index(now)];
    e->used = 1;
    snprintf(e->exe, sizeof(e->exe), "%s", pi->exe);
    snprintf(e->cmdline, sizeof(e->cmdline), "%s", pi->cmdline);
    e->judgement = *j;
    e->expires = now + ttl;

    pthread_mutex_unlock(&g_lock);
}

int blocklist_match(const struct eg_proc_info *pi, struct eg_judgement *out)
{
    time_t now = time(NULL);
    int found = -1;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < EG_BLOCKLIST_SIZE; i++) {
        if (!is_live(&g_entries[i], now) || !matches(&g_entries[i], pi))
            continue;
        *out = g_entries[i].judgement;
        found = 0;
        break;
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}


static int is_live(const struct blocklist_entry *e, time_t now)
{
    return e->used && e->expires > now;
}

static int matches(const struct blocklist_entry *e,
                   const struct eg_proc_info *pi)
{
    return strcmp(e->exe, pi->exe) == 0 &&
           strcmp(e->cmdline, pi->cmdline) == 0;
}

// 잠금을 잡은 상태에서 호출, 빈 칸이나 만료 칸 우선, 없으면 만료가 가장 이른 칸
static int free_or_earliest_index(time_t now)
{
    int earliest = 0;

    for (int i = 0; i < EG_BLOCKLIST_SIZE; i++) {
        if (!is_live(&g_entries[i], now))
            return i;
        if (g_entries[i].expires < g_entries[earliest].expires)
            earliest = i;
    }
    return earliest;
}
