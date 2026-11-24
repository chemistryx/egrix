/**
 * HTTP 서버 공통 함수 (소켓 직접 구현, HTTP/1.1)
 * 요청마다 연결 종료 (keep-alive 미지원)
 */
#ifndef EGRIX_HTTP_H
#define EGRIX_HTTP_H

#include <stddef.h>
#include <stdint.h>

#define EG_HTTP_BACKLOG 16 // accept 대기열 길이

/**
 * addr:port에 TCP 수신 소켓 생성 (socket, bind, listen)
 * 재시작 시 포트 재사용을 위해 SO_REUSEADDR 설정
 * 반환값: 수신 소켓 fd, 실패 시 -1 (errno 유지)
 */
int http_listen(const char *addr, uint16_t port);

/**
 * 상태 줄, 헤더, 본문을 순서대로 전송
 * status_line 예: "200 OK", content_type 예: "text/plain"
 * 반환값: 성공 0, 실패 -1
 */
int http_send(int fd, const char *status_line, const char *content_type,
              const char *body, size_t body_len);

#endif // EGRIX_HTTP_H
