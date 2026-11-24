// 스레드 간 메시지 큐
#include "core/queue.h"

#include <stdlib.h>
#include <string.h>


int queue_init(struct eg_queue *q, size_t item_size, int capacity)
{
    q->items = malloc(item_size * (size_t)capacity);
    if (q->items == NULL)
        return -1;

    q->item_size = item_size;
    q->capacity = capacity;
    q->head = 0;
    q->count = 0;
    q->closed = 0;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->not_empty, NULL);
    return 0;
}

void queue_destroy(struct eg_queue *q)
{
    pthread_cond_destroy(&q->not_empty);
    pthread_mutex_destroy(&q->lock);
    free(q->items);
    q->items = NULL;
}

int queue_push(struct eg_queue *q, const void *item)
{
    pthread_mutex_lock(&q->lock);

    if (q->closed || q->count >= q->capacity) {
        pthread_mutex_unlock(&q->lock);
        return -1;
    }

    int tail = (q->head + q->count) % q->capacity;
    memcpy(q->items + (size_t)tail * q->item_size, item, q->item_size);
    q->count++;

    pthread_cond_signal(&q->not_empty);
    pthread_mutex_unlock(&q->lock);
    return 0;
}

int queue_pop(struct eg_queue *q, void *item)
{
    pthread_mutex_lock(&q->lock);

    // 깨어난 뒤에도 조건 재확인 (spurious wakeup 대비)
    while (q->count == 0 && !q->closed)
        pthread_cond_wait(&q->not_empty, &q->lock);

    if (q->count == 0) {
        pthread_mutex_unlock(&q->lock);
        return -1; // 닫힘
    }

    memcpy(item, q->items + (size_t)q->head * q->item_size, q->item_size);
    q->head = (q->head + 1) % q->capacity;
    q->count--;

    pthread_mutex_unlock(&q->lock);
    return 0;
}

void queue_close(struct eg_queue *q)
{
    pthread_mutex_lock(&q->lock);
    q->closed = 1;
    pthread_cond_broadcast(&q->not_empty);
    pthread_mutex_unlock(&q->lock);
}
