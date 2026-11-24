/**
 * 웹 대시보드 서버 스레드
 * 접속마다 요청 하나를 처리하고 연결 종료
 * 경로: GET / (대시보드), GET /api/status (데몬 상태 JSON)
 * /api/ 응답 형식: 성공 {"status": true, "data": {...}},
 *   실패 {"status": false, "error": "Not Found"}
 */
#ifndef EGRIX_WEB_H
#define EGRIX_WEB_H

#include <stdint.h>

#define EG_WEB_PORT_TRIES 10 // 시작 포트부터 시도할 포트 수
#define EG_WEB_POLL_MS 500 // 종료 요청 확인 주기

/**
 * 수신 소켓 생성 후 웹 스레드 시작
 * port가 사용 중이면 port+1부터 EG_WEB_PORT_TRIES개까지 차례로 시도
 * 반환값: 실제 사용 포트, 실패 시 -1
 */
int web_start(const char *addr, uint16_t port);

// 웹 스레드 종료 대기, 수신 소켓 닫기
void web_stop(void);

#endif // EGRIX_WEB_H
