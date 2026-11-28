/**
 * SSE(Server-Sent Events) 스트림 전송 (웹 스레드 전용)
 * 응답 헤더 전송 후 연결을 유지하며 "event: 이름\nid: N\ndata: {JSON}\n\n" 전송
 * 이벤트 이름은 REST 경로 이름 (events, connections, status)
 * 경로 처리는 web/router, 연결 유지와 여러 스트림으로의 전달은 web.c가 담당
 */
#ifndef EGRIX_SSE_H
#define EGRIX_SSE_H

#include <json-c/json.h>
#include <stddef.h>
#include <stdint.h>

#include "core/event_filter.h"
#include "web/conn_watch.h"
#include "web/http.h"

#define EG_SSE_RETRY_MS 3000 // 연결이 끊겼을 때 브라우저 재접속 대기
#define EG_SSE_STATUS_MS 15000 // status 전송 간격 (연결 유지 겸 상태 갱신)
#define EG_SSE_MESSAGE_MAX 8192 // 메시지 하나의 전송 크기 상한

struct eg_sse_stream {
    int fd;
    int live; // 처음 동기화를 마치고 대기 없는 전송으로 전환했으면 1
    uint64_t last_id; // 마지막으로 보낸 이벤트 id
    struct eg_event_filter filter; // events에 적용
};

/**
 * 스트림 시작 id 결정, 헤더나 쿼리 값이 숫자가 아니면 -1
 * 우선순위: Last-Event-ID 헤더(브라우저 자동 재접속) > since 쿼리 >
 *   현재 마지막 id (이후 새 이벤트만)
 * 현재 마지막 id보다 큰 값은 데몬 재시작 전의 id로 보고 0으로 처리
 */
int sse_resolve_since(const struct eg_http_request *req, uint64_t *since);

// SSE 응답 헤더와 재접속 대기 시간 전송, 실패 시 -1
int sse_send_headers(int fd);

/**
 * 헤더를 보낸 연결에 현재 상태를 보내고 live로 전환
 * 순서: status, 연결 표 전체(connections added), since 이후 밀린 events
 * 처음 동기화는 크기가 클 수 있어 소켓의 전송 제한 안에서 대기하며 전송
 * 반환값: 성공 0, 전송 실패 -1 (호출자가 연결 종료)
 */
int sse_start(struct eg_sse_stream *s, int fd, uint64_t since,
              const struct eg_event_filter *filter);

// 마지막으로 보낸 id 이후 filter와 일치하는 이벤트 전송, 실패 시 -1
int sse_push_events(struct eg_sse_stream *s);

// status 전송, 실패 시 -1
int sse_send_status(struct eg_sse_stream *s);

/**
 * connections 메시지를 buf에 작성 (여러 스트림에 같은 내용을 보낼 때 1회 작성)
 * 추가, 변경은 {"type", "conn": 연결 항목}, 삭제는 {"type": "removed", "id"}
 * 반환값: 작성한 길이, buf가 부족하면 -1
 */
int sse_format_conn(char *buf, size_t size, enum eg_conn_change change,
                    unsigned long id, const struct eg_conn_entry *e);

/**
 * 작성한 메시지 전송
 * live 전에는 전송 제한 안에서 대기, live 후에는 대기 없이 한 번에 전송
 * 받는 쪽이 느려 한 번에 보내지 못하면 -1 (브라우저가 재접속해 다시 동기화)
 */
/**
 * incidents 메시지 작성 (data는 /api/incidents 목록 항목 하나)
 * 반환값: 길이, buf가 부족하면 -1
 */
int sse_format_incident(char *buf, size_t size, json_object *summary);

int sse_send(struct eg_sse_stream *s, const char *buf, int len);

#endif // EGRIX_SSE_H
