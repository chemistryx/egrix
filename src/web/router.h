/**
 * 경로별 요청 처리 (API 계층)
 *   GET /: 대시보드 화면
 *   GET /api/status: 데몬 가동 여부와 가동 시간
 *   GET /api/connections: 지금 열려 있는 아웃바운드 연결과 판정 (연결 표)
 *   GET /api/events?since=N: 지나간 판정, 대응 기록 (타임라인 첫 로딩)
 * /api/ 응답 형식: 성공 {"status": true, "data": {...}},
 *   실패 {"status": false, "error": "Not Found"}
 * 비 API 경로의 오류는 텍스트 응답
 */
#ifndef EGRIX_ROUTER_H
#define EGRIX_ROUTER_H

#include "web/http.h"

// 가동 시간 기준점 기록, 웹 스레드 시작 전 1회 호출
void router_init(void);

/**
 * 경로 표에서 처리 함수를 찾아 응답 전송
 * 없는 경로 404, 메서드가 다르면 405 (Allow 헤더 포함), 처리 실패 500
 * 반환값: 보낸 응답의 상태 코드
 */
int router_dispatch(int fd, const struct eg_http_request *req);

#endif // EGRIX_ROUTER_H
