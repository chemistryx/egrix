/**
 * 웹 대시보드 서버 스레드 (연결 계층)
 * poll 이벤트 루프 하나로 여러 연결을 동시에 처리
 * 연결마다 요청 하나를 처리하고 종료 (SSE 스트림은 연결 유지)
 * 경로별 처리는 web/router
 */
#ifndef EGRIX_WEB_H
#define EGRIX_WEB_H

#include <stdint.h>

#define EG_WEB_POLL_MS 500 // 종료 요청, 시간 초과 확인 주기
#define EG_WEB_MAX_CLIENTS 64 // 동시 연결 수 상한
#define EG_WEB_REQUEST_TIMEOUT_MS 2000 // 요청 헤더를 다 받기까지의 제한
#define EG_WEB_SEND_TIMEOUT_SEC 2 // 응답 전송 제한

// 수신 소켓 생성, 포트 사용 중 등 실패 시 -1 (errno 유지)
int web_listen(const char *addr, uint16_t port);

/**
 * web_listen 이후 웹 스레드 시작, 실패 시 -1
 * web_root는 대시보드 화면 파일 디렉터리, monitor는 /api/status의 실행 모드
 */
int web_start(const char *web_root, int monitor);

// 웹 스레드 종료 대기, 열린 연결과 수신 소켓 닫기
void web_stop(void);

#endif // EGRIX_WEB_H
