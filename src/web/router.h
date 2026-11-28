/**
 * 경로별 요청 처리 (API 계층)
 *   GET /, 그 외 /api/ 밖의 경로: web_root의 대시보드 화면 파일 (web/static)
 *   GET /api/status: 데몬 가동 시간과 시작 이후 누적 판정 수
 *   GET /api/connections: 지금 열려 있는 아웃바운드 연결과 판정 (연결 표)
 *   GET /api/stats: 최근 60분의 분 단위 판정 수, 연결 수 (수치 카드, 차트)
 *   GET /api/events?before=N&limit=M&filter=F: 지나간 판정, 대응 기록 조회
 *   GET /api/stream?since=N&filter=F: 이벤트, 연결 표, 상태의 실시간 수신 (SSE)
 *   GET /api/session: 현재 로그인 상태
 *   POST /api/review: REVIEW 연결의 허용, 차단 결정 (core/review)
 *   POST /api/login, /api/logout: 대시보드 로그인, 로그아웃 (web/auth)
 * /login, /assets/, /api/login, /api/session 외에는 로그인 세션 필요
 * /api/ 응답 형식: 성공 {"status": true, "data": {...}},
 *   실패 {"status": false, "error": "Not Found"}
 * 비 API 경로의 오류는 텍스트 응답
 */
#ifndef EGRIX_ROUTER_H
#define EGRIX_ROUTER_H

#include <json-c/json.h>
#include <stdint.h>

#include "core/event_filter.h"
#include "web/http.h"

/**
 * 요청 처리 결과
 * stream이 1이면 SSE 응답 헤더까지 보낸 상태,
 *   호출자가 연결을 유지하며 since 이후 filter와 일치하는 이벤트 전송
 */
struct eg_route_result {
    int status; // 보낸 응답의 상태 코드 (로그용)
    int stream;
    uint64_t since;
    struct eg_event_filter filter;
};

/**
 * 가동 시간 기준점, 화면 파일 디렉터리, 실행 모드 기록
 * 웹 스레드 시작 전 1회 호출
 */
void router_init(const char *web_root, int dry_run);

/**
 * GET /api/status와 스트림 status 이벤트의 data
 * {"version": "1.0.0", "mode": "enforcing|dry-run", "uptime_sec": N,
 *  "counts": {"block", "review", "action", "error"}}
 */
json_object *router_status(void);

/**
 * 경로 표에서 처리 함수를 찾아 응답 전송
 * 없는 경로 404, 메서드가 다르면 405 (Allow 헤더 포함), 처리 실패 500
 */
void router_dispatch(int fd, const struct eg_http_request *req,
                     struct eg_route_result *res);

#endif // EGRIX_ROUTER_H
