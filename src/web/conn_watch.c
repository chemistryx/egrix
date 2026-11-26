#include "web/conn_watch.h"

#include <stdio.h>
#include <string.h>

// 변경 판단에 쓰는 값만 보관
struct watched {
    unsigned long inode;
    pid_t pid;
    enum eg_verdict verdict;
    double confidence;
    char source[EG_SOURCE_LEN];
    char category[EG_CATEGORY_LEN];
};

static struct watched g_sent[EG_CONN_STATE_MAX]; // inode 오름차순
static int g_sent_n;

static void remember(struct watched *w, const struct eg_conn_entry *e);
static int changed(const struct watched *w, const struct eg_conn_entry *e);


void conn_watch_update(conn_watch_fn fn, void *ctx)
{
    conn_state_rdlock();
    int n;
    const struct eg_conn_entry *list = conn_state_list(&n);

    // 두 목록 모두 inode 오름차순이므로 앞에서부터 나란히 비교
    int i = 0;
    int j = 0;
    while (i < g_sent_n || j < n) {
        if (j >= n || (i < g_sent_n && g_sent[i].inode < list[j].conn.inode)) {
            fn(EG_CONN_REMOVED, g_sent[i].inode, NULL, ctx);
            i++;
        } else if (i >= g_sent_n || list[j].conn.inode < g_sent[i].inode) {
            fn(EG_CONN_ADDED, list[j].conn.inode, &list[j], ctx);
            j++;
        } else {
            if (changed(&g_sent[i], &list[j]))
                fn(EG_CONN_MODIFIED, list[j].conn.inode, &list[j], ctx);
            i++;
            j++;
        }
    }

    for (j = 0; j < n; j++)
        remember(&g_sent[j], &list[j]);
    g_sent_n = n;
    conn_state_unlock();
}

void conn_watch_snapshot(conn_watch_fn fn, void *ctx)
{
    conn_state_rdlock();
    int n;
    const struct eg_conn_entry *list = conn_state_list(&n);
    for (int i = 0; i < n; i++)
        fn(EG_CONN_ADDED, list[i].conn.inode, &list[i], ctx);
    conn_state_unlock();
}


static void remember(struct watched *w, const struct eg_conn_entry *e)
{
    const struct eg_judgement *j = &e->judgement;
    w->inode = e->conn.inode;
    w->pid = e->pid;
    w->verdict = j->verdict;
    w->confidence = j->confidence;
    snprintf(w->source, sizeof(w->source), "%s", j->source);
    snprintf(w->category, sizeof(w->category), "%s", j->category);
}

// 같은 소켓의 pid나 판정이 바뀌었으면 1
static int changed(const struct watched *w, const struct eg_conn_entry *e)
{
    const struct eg_judgement *j = &e->judgement;
    if (w->pid != e->pid || w->verdict != j->verdict)
        return 1;
    if (w->confidence != j->confidence)
        return 1;
    return strcmp(w->source, j->source) != 0 ||
           strcmp(w->category, j->category) != 0;
}
