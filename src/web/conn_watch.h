/**
 * 연결 표 변경 감지 (웹 스레드 전용)
 * 직전에 전달한 연결 목록과 conn_state의 공개 목록을 inode 순으로 비교해
 * 추가, 변경(pid나 판정), 삭제를 콜백으로 전달
 * 콜백은 conn_state 읽기 잠금 안에서 호출되므로 대기 없는 작업만 수행
 */
#ifndef EGRIX_CONN_WATCH_H
#define EGRIX_CONN_WATCH_H

#include "core/conn_state.h"

enum eg_conn_change {
    EG_CONN_ADDED,
    EG_CONN_MODIFIED,
    EG_CONN_REMOVED,
};

/**
 * 변경 하나 전달, id는 소켓 inode
 * e는 삭제(EG_CONN_REMOVED)일 때 NULL
 */
typedef void (*conn_watch_fn)(enum eg_conn_change change, unsigned long id,
                              const struct eg_conn_entry *e, void *ctx);

// 직전 전달 이후 바뀐 연결을 fn으로 전달하고 기준 목록 갱신
void conn_watch_update(conn_watch_fn fn, void *ctx);

// 현재 공개 목록 전체를 EG_CONN_ADDED로 전달 (새 스트림의 처음 동기화)
void conn_watch_snapshot(conn_watch_fn fn, void *ctx);

#endif // EGRIX_CONN_WATCH_H
