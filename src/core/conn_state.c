#include "core/conn_state.h"
#include "core/logger.h"
#include "core/notify.h"
#include "core/stats.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct conn_list {
    struct eg_conn_entry entries[EG_CONN_STATE_MAX];
    int n;
    int dropped; // 가득 차서 기록하지 못한 연결 수
};

static struct conn_list g_buffers[2];
static struct conn_list *g_published = &g_buffers[0]; // 웹 스레드가 읽는 쪽
static struct conn_list *g_building = &g_buffers[1]; // 스캔 스레드가 쓰는 쪽
static pthread_rwlock_t g_lock = PTHREAD_RWLOCK_INITIALIZER;
static int g_overflow_warned; // 초과 경고 반복 방지

static int cmp_entry(const void *a, const void *b);
static int count_pending(const struct conn_list *list);
static void warn_overflow(int dropped);


void conn_state_begin(void)
{
    g_building->n = 0;
    g_building->dropped = 0;
}

void conn_state_add(const struct eg_conn_entry *e)
{
    if (g_building->n >= EG_CONN_STATE_MAX) {
        g_building->dropped++;
        return;
    }
    g_building->entries[g_building->n++] = *e;
}

const struct eg_conn_entry *conn_state_prev(unsigned long inode)
{
    struct eg_conn_entry key;
    key.conn.inode = inode;

    return bsearch(&key, g_published->entries, (size_t)g_published->n,
                   sizeof(key), cmp_entry);
}

void conn_state_commit(void)
{
    warn_overflow(g_building->dropped);
    qsort(g_building->entries, (size_t)g_building->n,
          sizeof(g_building->entries[0]), cmp_entry);
    stats_record_conns(g_building->n, count_pending(g_building));

    // 잠금 구간은 포인터 교체뿐
    pthread_rwlock_wrlock(&g_lock);
    struct conn_list *tmp = g_published;
    g_published = g_building;
    g_building = tmp;
    pthread_rwlock_unlock(&g_lock);
    notify_send(EG_NOTIFY_CONNS);
}

void conn_state_rdlock(void)
{
    pthread_rwlock_rdlock(&g_lock);
}

const struct eg_conn_entry *conn_state_list(int *count)
{
    *count = g_published->n;
    return g_published->entries;
}

void conn_state_unlock(void)
{
    pthread_rwlock_unlock(&g_lock);
}

void conn_entry_fill(struct eg_conn_entry *e, const struct eg_conn *c,
                     const struct eg_proc_info *pi,
                     const struct eg_judgement *j, time_t first_seen)
{
    memset(e, 0, sizeof(*e));
    e->conn = *c;
    e->pid = pi->pid;
    snprintf(e->comm, sizeof(e->comm), "%s", pi->comm);
    snprintf(e->user, sizeof(e->user), "%s", pi->user);
    snprintf(e->exe, sizeof(e->exe), "%.*s", EG_CONN_EXE_LEN - 1, pi->exe);
    proc_brief_fill(pi, &e->proc);
    e->judgement = *j;
    e->first_seen = first_seen;
}


// inode 오름차순 (conn_state_prev 이진 탐색용)
static int cmp_entry(const void *a, const void *b)
{
    unsigned long x = ((const struct eg_conn_entry *)a)->conn.inode;
    unsigned long y = ((const struct eg_conn_entry *)b)->conn.inode;

    if (x < y)
        return -1;
    if (x > y)
        return 1;
    return 0;
}

static int count_pending(const struct conn_list *list)
{
    int pending = 0;
    for (int i = 0; i < list->n; i++) {
        if (list->entries[i].judgement.verdict == EG_VERDICT_PENDING)
            pending++;
    }
    return pending;
}

// 넘치기 시작한 스캔에서 1회 경고, 다시 줄어들면 경고 상태 해제
static void warn_overflow(int dropped)
{
    if (dropped == 0) {
        g_overflow_warned = 0;
        return;
    }
    if (g_overflow_warned)
        return;

    log_warn("connection table full (%d max), %d connection(s) not tracked",
             EG_CONN_STATE_MAX, dropped);
    g_overflow_warned = 1;
}
