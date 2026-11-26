/**
 * 경로별 요청 처리 (API 계층)
 *   GET /, 그 외 /api/ 밖의 경로: web_root의 대시보드 화면 파일 (web/static)
 *   GET /api/status: 데몬 가동 시간과 시작 이후 누적 판정 수
 *   GET /api/connections: 지금 열려 있는 아웃바운드 연결과 판정 (연결 표)
 *   GET /api/events?before=N&limit=M: 지나간 판정, 대응 기록 (최신 순 페이지 조회)
 *   GET /api/events/stream: 새 판정, 대응 실시간 수신 (타임라인 갱신, SSE)
 *   GET /api/session: 현재 로그인 상태
 *   POST /api/login, /api/logout: 대시보드 로그인, 로그아웃 (web/auth)
 * 인증을 쓰면 /login.html, /api/login, /api/session 외에는 세션 쿠키 필요
 * /api/ 응답 형식: 성공 {"status": true, "data": {...}},
 *   실패 {"status": false, "error": "Not Found"}
 * 비 API 경로의 오류는 텍스트 응답
 */
#ifndef EGRIX_ROUTER_H
#define EGRIX_ROUTER_H

#include <stdint.h>

#include "web/http.h"

/**
 * 요청 처리 결과
 * stream이 1이면 SSE 응답 헤더까지 보낸 상태,
 *   호출자가 연결을 유지하며 since 이후 이벤트 전송
 */
struct eg_route_result {
    int status; // 보낸 응답의 상태 코드 (로그용)
    int stream;
    uint64_t since;
};

// 가동 시간 기준점과 화면 파일 디렉터리 기록, 웹 스레드 시작 전 1회 호출
void router_init(const char *web_root);

/**
 * 경로 표에서 처리 함수를 찾아 응답 전송
 * 없는 경로 404, 메서드가 다르면 405 (Allow 헤더 포함), 처리 실패 500
 */
void router_dispatch(int fd, const struct eg_http_request *req,
                     struct eg_route_result *res);

#endif // EGRIX_ROUTER_H
