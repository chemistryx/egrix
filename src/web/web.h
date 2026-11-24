/**
 * 웹 대시보드 서버 스레드 (연결 계층)
 * poll 이벤트 루프 하나로 여러 연결을 동시에 처리
 * 연결마다 요청 하나를 처리하고 종료, 경로별 처리는 web/router
 */
#ifndef EGRIX_WEB_H
#define EGRIX_WEB_H

#include <stdint.h>

#define EG_WEB_PORT_TRIES 10 // 시작 포트부터 시도할 포트 수
#define EG_WEB_POLL_MS 500 // 종료 요청, 시간 초과 확인 주기
#define EG_WEB_MAX_CLIENTS 64 // 동시 연결 수 상한
#define EG_WEB_REQUEST_TIMEOUT_MS 2000 // 요청 헤더를 다 받기까지의 제한
#define EG_WEB_SEND_TIMEOUT_SEC 2 // 응답 전송 제한

/**
 * 수신 소켓 생성 후 웹 스레드 시작
 * port가 사용 중이면 port+1부터 EG_WEB_PORT_TRIES개까지 차례로 시도
 * 반환값: 실제 사용 포트, 실패 시 -1
 */
int web_start(const char *addr, uint16_t port);

// 웹 스레드 종료 대기, 열린 연결과 수신 소켓 닫기
void web_stop(void);

#endif // EGRIX_WEB_H
