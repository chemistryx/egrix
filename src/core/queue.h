/**
 * 스레드 간 메시지 큐 (고정 크기 항목, 용량 제한 원형 버퍼)
 * push는 비차단, pop은 항목이 생길 때까지 대기
 */
#ifndef EGRIX_QUEUE_H
#define EGRIX_QUEUE_H

#include <pthread.h>
#include <stddef.h>

struct eg_queue {
    char *items;
    size_t item_size;
    int capacity;
    int head; // 다음 pop 위치
    int count;
    int closed;
    pthread_mutex_t lock;
    pthread_cond_t not_empty;
};

// 실패 시 -1 (메모리 부족)
int queue_init(struct eg_queue *q, size_t item_size, int capacity);
void queue_destroy(struct eg_queue *q);

// item 복사 후 추가, 가득 찼거나 닫혔으면 -1
int queue_push(struct eg_queue *q, const void *item);

/**
 * 항목 하나를 item에 복사 후 제거, 비어 있으면 대기
 * 닫힌 뒤 비어 있으면 -1 (스레드 종료 신호)
 */
int queue_pop(struct eg_queue *q, void *item);

// 대기 중인 pop을 모두 재개, 이후 push 거부
void queue_close(struct eg_queue *q);

#endif // EGRIX_QUEUE_H
