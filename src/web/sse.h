/**
 * SSE(Server-Sent Events) 전송 형식
 * 응답 헤더 전송 후 연결을 유지하며 이벤트마다 "id: N\ndata: {JSON}\n\n" 전송
 * 경로 처리는 web/router, 연결 유지와 전송 시점은 web.c 이벤트 루프가 담당
 */
#ifndef EGRIX_SSE_H
#define EGRIX_SSE_H

#include <stdint.h>

#include "core/event_ring.h"
#include "web/http.h"

#define EG_SSE_RETRY_MS 3000 // 연결이 끊겼을 때 브라우저 재접속 대기
#define EG_SSE_PING_MS 15000 // 이벤트가 없을 때 연결 유지 신호 간격

/**
 * 스트림 시작 id 결정, 헤더나 쿼리 값이 숫자가 아니면 -1
 * 우선순위: Last-Event-ID 헤더(브라우저 자동 재접속) > since 쿼리 >
 *   현재 마지막 id (이후 새 이벤트만)
 * 현재 마지막 id보다 큰 값은 데몬 재시작 전의 id로 보고 0으로 처리
 */
int sse_resolve_since(const struct eg_http_request *req, uint64_t *since);

// SSE 응답 헤더와 재접속 대기 시간 전송, 실패 시 -1
int sse_send_headers(int fd);

// 이벤트 하나 전송, 실패 시 -1 (호출자는 연결 종료)
int sse_send_event(int fd, const struct eg_event_record *r);

// 연결 유지용 주석 줄 ": ping" 전송, 실패 시 -1
int sse_send_ping(int fd);

#endif // EGRIX_SSE_H
