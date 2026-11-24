// LLM 판정 캐시
#include "detect/verdict_cache.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

static struct eg_cache_entry g_entries[EG_CACHE_SIZE];
static pthread_rwlock_t g_lock = PTHREAD_RWLOCK_INITIALIZER;

static int find_index(const struct eg_cache_key *key);
static int free_or_oldest_index(void);


void cache_key_make(struct eg_cache_key *key, const struct eg_conn *c,
                    const char *exe)
{
    memset(key, 0, sizeof(*key));
    snprintf(key->exe, sizeof(key->exe), "%s", exe);
    key->family = c->family;
    key->dst = c->raddr;
    key->port = c->rport;
}

int verdict_cache_lookup(const struct eg_cache_key *key,
                         struct eg_judgement *out)
{
    pthread_rwlock_rdlock(&g_lock);

    int i = find_index(key);
    if (i >= 0)
        *out = g_entries[i].judgement;

    pthread_rwlock_unlock(&g_lock);
    return (i >= 0) ? 0 : -1;
}

int verdict_cache_reserve(const struct eg_cache_key *key)
{
    pthread_rwlock_wrlock(&g_lock);

    if (find_index(key) >= 0) {
        pthread_rwlock_unlock(&g_lock);
        return 0;
    }

    struct eg_cache_entry *e = &g_entries[free_or_oldest_index()];
    memset(e, 0, sizeof(*e));
    e->key = *key;
    e->used = 1;
    e->judgement.verdict = EG_VERDICT_PENDING;
    e->updated = time(NULL);

    pthread_rwlock_unlock(&g_lock);
    return 1;
}

void verdict_cache_store(const struct eg_cache_key *key,
                         const struct eg_judgement *j)
{
    pthread_rwlock_wrlock(&g_lock);

    int i = find_index(key);
    if (i < 0) {
        i = free_or_oldest_index();
        g_entries[i].key = *key;
        g_entries[i].used = 1;
    }
    g_entries[i].judgement = *j;
    g_entries[i].updated = time(NULL);

    pthread_rwlock_unlock(&g_lock);
}

void verdict_cache_remove(const struct eg_cache_key *key)
{
    pthread_rwlock_wrlock(&g_lock);

    int i = find_index(key);
    if (i >= 0)
        g_entries[i].used = 0;

    pthread_rwlock_unlock(&g_lock);
}


// 잠금을 잡은 상태에서 호출, 없으면 -1
static int find_index(const struct eg_cache_key *key)
{
    for (int i = 0; i < EG_CACHE_SIZE; i++) {
        if (!g_entries[i].used)
            continue;
        if (memcmp(&g_entries[i].key, key, sizeof(*key)) == 0)
            return i;
    }
    return -1;
}

// 잠금을 잡은 상태에서 호출, 빈 칸 우선, 없으면 가장 오래된 칸
static int free_or_oldest_index(void)
{
    int oldest = 0;

    for (int i = 0; i < EG_CACHE_SIZE; i++) {
        if (!g_entries[i].used)
            return i;
        if (g_entries[i].updated < g_entries[oldest].updated)
            oldest = i;
    }
    return oldest;
}
