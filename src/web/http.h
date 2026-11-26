/**
 * HTTP 서버 공통 함수 (소켓 직접 구현, HTTP/1.1)
 * 요청마다 연결 종료 (keep-alive 미지원), 요청 본문 미지원 (헤더까지만 읽음)
 * 소켓 읽기와 시간 제한은 호출자(web.c 이벤트 루프)가 담당
 */
#ifndef EGRIX_HTTP_H
#define EGRIX_HTTP_H

#include <stddef.h>
#include <stdint.h>

#define EG_HTTP_BACKLOG 16 // accept 대기열 길이
#define EG_HTTP_MAX_REQUEST 8192 // 요청 줄 + 헤더 최대 크기
#define EG_HTTP_INCOMPLETE 1 // http_parse_request: 헤더 끝 미도착
#define EG_HTTP_METHOD_LEN 8
#define EG_HTTP_PATH_LEN 1024 // 경로와 쿼리 문자열을 합친 최대 길이
#define EG_HTTP_ID_LEN 32
#define EG_HTTP_BODY_MAX 1024 // 요청 본문 최대 크기 (로그인 폼)
#define EG_HTTP_COOKIE_LEN 512

struct eg_http_request {
    char method[EG_HTTP_METHOD_LEN];
    char path[EG_HTTP_PATH_LEN]; // "?" 앞부분, 경로 분기 기준
    char query[EG_HTTP_PATH_LEN]; // "?" 뒷부분 (예: "since=120"), 없으면 ""
    char last_event_id[EG_HTTP_ID_LEN]; // SSE 재접속 시 Last-Event-ID 헤더
    char cookie[EG_HTTP_COOKIE_LEN]; // Cookie 헤더 값, 없으면 ""
    char body[EG_HTTP_BODY_MAX]; // Content-Length만큼의 본문 ('\0' 종료)
    size_t body_len;
};

/**
 * addr:port에 TCP 수신 소켓 생성 (socket, bind, listen)
 * 재시작 시 포트 재사용을 위해 SO_REUSEADDR 설정
 * 반환값: 수신 소켓 fd, 실패 시 -1 (errno 유지)
 */
int http_listen(const char *addr, uint16_t port);

/**
 * 지금까지 받은 요청 버퍼(buf, len바이트, '\0' 종료) 해석
 * 헤더 끝(빈 줄)이 있으면 요청 줄(메서드, 경로, 쿼리, 버전),
 * Last-Event-ID, Cookie 헤더, Content-Length만큼의 본문을 out에 저장
 * 반환값: 성공 0, 헤더 끝이나 본문 미도착 EG_HTTP_INCOMPLETE,
 *   형식 오류 400, 본문 과다 413, 경로 과다 414
 */
int http_parse_request(const char *buf, size_t len,
                       struct eg_http_request *out);

/**
 * 상태 줄, 헤더, 본문을 순서대로 전송
 * status 예: 200, content_type 예: "application/json"
 * 반환값: 성공 0, 실패 -1
 */
int http_send(int fd, int status, const char *content_type,
              const char *body, size_t body_len);

/**
 * http_send에 추가 헤더를 붙여 전송
 * extra_header는 "Name: value\r\n" 형식, 없으면 NULL
 */
int http_send_headers(int fd, int status, const char *content_type,
                      const char *extra_header, const char *body,
                      size_t body_len);

// 버퍼 전체를 그대로 전송 (상태 줄과 헤더를 직접 구성하는 SSE 시작용)
int http_send_raw(int fd, const char *buf, size_t len);

/**
 * 기다리지 않고 한 번에 전송 (SSE 스트림용)
 * 소켓 버퍼가 부족해 일부만 보내졌거나 실패하면 -1, 호출자는 연결 종료
 */
int http_send_nowait(int fd, const char *buf, size_t len);

/**
 * 오류 응답 전송, 본문은 상태 문구 (예: "404 Not Found")
 * allow는 405 응답의 Allow 헤더 값, 그 외 NULL
 */
int http_send_error(int fd, int status, const char *allow);

/**
 * 쿼리 문자열이나 폼 본문("since=120&x=1")에서 key의 값을 out에 복사
 * URL 디코딩 적용 (%XX, '+'는 공백)
 * 반환값: 찾으면 0, 없으면 -1
 */
int http_query_get(const char *query, const char *key, char *out,
                   size_t size);

/**
 * 쿼리 문자열에서 key의 값을 0 이상의 정수로 해석
 * 반환값: 성공 또는 key 없음 0 (없으면 out 유지), 숫자가 아니면 -1
 */
int http_query_u64(const char *query, const char *key, uint64_t *out);

// Cookie 헤더("a=1; b=2")에서 name의 값을 out에 복사, 없으면 -1
int http_cookie_get(const char *cookie, const char *name, char *out,
                    size_t size);

// 숫자로만 구성된 문자열을 정수로 해석, 아니면 -1
int http_parse_u64(const char *s, uint64_t *out);

// 상태 코드의 문구 (예: 404 -> "Not Found")
const char *http_status_text(int status);

#endif // EGRIX_HTTP_H
