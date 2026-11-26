#include "core/stats.h"

#include <pthread.h>
#include <string.h>

static struct eg_stats_minute g_slots[EG_STATS_MINUTES]; // 칸 = 분 % 60
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static struct eg_stats_minute *current_slot(void);
static void clear_slot(struct eg_stats_minute *m, time_t start);


void stats_count_event(const char *tag)
{
    pthread_mutex_lock(&g_lock);
    struct eg_stats_minute *m = current_slot();
    if (strcmp(tag, "ALLOW") == 0)
        m->allow++;
    else if (strcmp(tag, "REVIEW") == 0)
        m->review++;
    else if (strcmp(tag, "BLOCK") == 0)
        m->block++;
    pthread_mutex_unlock(&g_lock);
}

void stats_record_conns(int conns, int pending)
{
    pthread_mutex_lock(&g_lock);
    struct eg_stats_minute *m = current_slot();
    if (conns > m->conns)
        m->conns = conns;
    if (pending > m->pending)
        m->pending = pending;
    pthread_mutex_unlock(&g_lock);
}

void stats_read(struct eg_stats_minute out[EG_STATS_MINUTES])
{
    time_t now_minute = time(NULL) / 60;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < EG_STATS_MINUTES; i++) {
        time_t minute = now_minute - (EG_STATS_MINUTES - 1) + i;
        const struct eg_stats_minute *m = &g_slots[minute % EG_STATS_MINUTES];

        // 칸에 남은 값이 60분보다 오래된 분이면 기록 없음
        if (m->start == minute * 60)
            out[i] = *m;
        else
            clear_slot(&out[i], minute * 60);
    }
    pthread_mutex_unlock(&g_lock);
}


// 현재 분의 칸, 이전 시간대의 값이 남아 있으면 비우고 반환 (잠금을 보유한 상태)
static struct eg_stats_minute *current_slot(void)
{
    time_t minute = time(NULL) / 60;
    struct eg_stats_minute *m = &g_slots[minute % EG_STATS_MINUTES];
    if (m->start != minute * 60)
        clear_slot(m, minute * 60);
    return m;
}

static void clear_slot(struct eg_stats_minute *m, time_t start)
{
    memset(m, 0, sizeof(*m));
    m->start = start;
    m->conns = -1;
    m->pending = -1;
}
