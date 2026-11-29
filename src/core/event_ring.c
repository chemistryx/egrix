#include "core/event_ring.h"
#include "core/event_match.h"
#include "core/notify.h"
#include "core/stats.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static struct eg_event_record g_ring[EG_EVENT_RING_SIZE];
static uint64_t g_last_id; // 마지막으로 기록한 id, 0이면 기록 없음
static struct eg_event_counts g_counts; // 종류별 누적 수
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static void fill_record(struct eg_event_record *r, enum eg_log_level level,
                        const char *tag, const struct eg_conn *c,
                        const struct eg_proc_info *pi,
                        const struct eg_judgement *judgement,
                        const char *message, const char *message_ko);
static uint64_t oldest_id(void);
static void count_tag(const char *tag);


void event_ring_push(enum eg_log_level level, const char *tag,
                     const struct eg_conn *c, const struct eg_proc_info *pi,
                     const struct eg_judgement *judgement,
                     const char *message, const char *message_ko)
{
    pthread_mutex_lock(&g_lock);

    // id를 링 크기로 나눈 나머지 칸에 기록 (가득 차면 가장 오래된 칸 재사용)
    g_last_id++;
    struct eg_event_record *r = &g_ring[g_last_id % EG_EVENT_RING_SIZE];
    fill_record(r, level, tag, c, pi, judgement, message, message_ko);
    r->id = g_last_id;
    count_tag(tag);

    pthread_mutex_unlock(&g_lock);
    stats_count_event(tag);
    notify_send(EG_NOTIFY_EVENTS);
}

int event_ring_read_since(uint64_t since, struct eg_event_record *out,
                          int max)
{
    pthread_mutex_lock(&g_lock);

    uint64_t from = since + 1;
    if (from < oldest_id())
        from = oldest_id(); // 이미 덮어쓴 구간은 건너뜀

    int count = 0;
    for (uint64_t id = from; id <= g_last_id && count < max; id++)
        out[count++] = g_ring[id % EG_EVENT_RING_SIZE];

    pthread_mutex_unlock(&g_lock);
    return count;
}

int event_ring_read_before(const struct eg_event_filter *f, uint64_t before,
                           struct eg_event_record *out, int max,
                           uint64_t *last_id, int *has_more)
{
    pthread_mutex_lock(&g_lock);

    uint64_t oldest = oldest_id();
    uint64_t id = g_last_id;
    if (before != 0 && before <= g_last_id)
        id = before - 1;

    // max개를 채운 뒤 일치하는 이벤트가 하나 더 있으면 has_more 설정
    int count = 0;
    *has_more = 0;
    for (; id >= oldest; id--) {
        const struct eg_event_record *r = &g_ring[id % EG_EVENT_RING_SIZE];
        if (f != NULL && !event_match(f, r))
            continue;
        if (count == max) {
            *has_more = 1;
            break;
        }
        out[count++] = *r;
    }

    *last_id = g_last_id;
    pthread_mutex_unlock(&g_lock);
    return count;
}

int event_ring_find_conn(unsigned long inode, struct eg_event_record *out,
                         int max)
{
    pthread_mutex_lock(&g_lock);

    // 최신부터 모은 뒤 뒤집어 오래된 순으로
    int count = 0;
    uint64_t oldest = oldest_id();
    for (uint64_t id = g_last_id; id >= oldest && id > 0 && count < max;
         id--) {
        const struct eg_event_record *r = &g_ring[id % EG_EVENT_RING_SIZE];
        if (r->conn.inode == inode)
            out[count++] = *r;
    }
    pthread_mutex_unlock(&g_lock);

    for (int i = 0; i < count / 2; i++) {
        struct eg_event_record tmp = out[i];
        out[i] = out[count - 1 - i];
        out[count - 1 - i] = tmp;
    }
    return count;
}

uint64_t event_ring_last_id(void)
{
    pthread_mutex_lock(&g_lock);
    uint64_t id = g_last_id;
    pthread_mutex_unlock(&g_lock);
    return id;
}

void event_ring_counts(struct eg_event_counts *out)
{
    pthread_mutex_lock(&g_lock);
    *out = g_counts;
    pthread_mutex_unlock(&g_lock);
}


// 링에 남아 있는 가장 오래된 id, 잠금을 보유한 상태에서 호출
static uint64_t oldest_id(void)
{
    if (g_last_id > EG_EVENT_RING_SIZE)
        return g_last_id - EG_EVENT_RING_SIZE + 1;
    return 1;
}

// 잠금을 보유한 상태에서 호출, 집계 대상이 아닌 종류(ALLOW, PENDING)는 무시
static void count_tag(const char *tag)
{
    if (strcmp(tag, "BLOCK") == 0)
        g_counts.block++;
    else if (strcmp(tag, "REVIEW") == 0)
        g_counts.review++;
    else if (strcmp(tag, "ACTION") == 0)
        g_counts.action++;
    else if (strcmp(tag, "ERROR") == 0)
        g_counts.error++;
}

static void fill_record(struct eg_event_record *r, enum eg_log_level level,
                        const char *tag, const struct eg_conn *c,
                        const struct eg_proc_info *pi,
                        const struct eg_judgement *judgement,
                        const char *message, const char *message_ko)
{
    memset(r, 0, sizeof(*r));
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    r->time = now.tv_sec;
    r->time_ms = (int)(now.tv_nsec / 1000000);
    r->level = level;
    snprintf(r->tag, sizeof(r->tag), "%s", tag);
    r->pid = pi->pid;
    snprintf(r->comm, sizeof(r->comm), "%s", pi->comm);
    snprintf(r->user, sizeof(r->user), "%s", pi->user);
    snprintf(r->exe, sizeof(r->exe), "%.*s", EG_EVENT_EXE_LEN - 1, pi->exe);
    proc_brief_fill(pi, &r->proc);
    r->conn = *c;

    if (judgement != NULL) {
        r->has_judgement = 1;
        r->judgement = *judgement;
    }
    if (message != NULL)
        snprintf(r->message, sizeof(r->message), "%s", message);
    if (message_ko != NULL)
        snprintf(r->message_ko, sizeof(r->message_ko), "%s", message_ko);
}
