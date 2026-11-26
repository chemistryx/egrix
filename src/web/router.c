#include "web/router.h"
#include "core/conn_state.h"
#include "core/event_ring.h"
#include "web/sse.h"
#include "web/static.h"
#include "web/view.h"

#include <json-c/json.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/**
 * 처리 함수는 보낸 응답의 상태 코드 반환 (로그용), 쿼리는 req->query
 * 응답을 보내기 전 실패 시 -1 반환, router_dispatch가 500 응답
 * 스트림을 여는 처리 함수만 res의 stream, since 설정
 */
typedef int (*route_handler)(int fd, const struct eg_http_request *req,
                             struct eg_route_result *res);

struct route {
    const char *method;
    const char *path;
    route_handler handler;
};

static time_t g_started;
static char g_web_root[PATH_MAX]; // 대시보드 화면 파일 디렉터리
static struct eg_event_record g_events[EG_EVENT_RING_SIZE]; // 웹 스레드 전용

static const struct route *find_route(const char *path);
static int is_api_path(const char *path);
static int send_api_ok(int fd, json_object *data);
static int send_api_error(int fd, int status, const char *allow);
static int send_error(int fd, const char *path, int status,
                      const char *allow);
static int send_static(int fd, const struct eg_http_request *req);
static int handle_status(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_connections(int fd, const struct eg_http_request *req,
                              struct eg_route_result *res);
static int handle_events(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_stream(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);

static const struct route ROUTES[] = {
    { "GET", "/api/status", handle_status }, // 데몬 상태
    { "GET", "/api/connections", handle_connections }, // 현재 연결 표
    { "GET", "/api/events", handle_events }, // 지나간 이벤트 기록
    { "GET", "/api/events/stream", handle_stream }, // 새 이벤트 실시간 수신
};


void router_init(const char *web_root)
{
    g_started = time(NULL);
    snprintf(g_web_root, sizeof(g_web_root), "%s", web_root);
}

void router_dispatch(int fd, const struct eg_http_request *req,
                     struct eg_route_result *res)
{
    res->status = 0;
    res->stream = 0;
    res->since = 0;

    const struct route *r = find_route(req->path);
    if (r == NULL && !is_api_path(req->path)) {
        res->status = send_static(fd, req);
        return;
    }
    if (r == NULL) {
        res->status = send_error(fd, req->path, 404, NULL);
        return;
    }
    if (strcmp(req->method, r->method) != 0) {
        res->status = send_error(fd, req->path, 405, r->method);
        return;
    }

    res->status = r->handler(fd, req, res);
    if (res->status < 0)
        res->status = send_error(fd, req->path, 500, NULL);
}


static const struct route *find_route(const char *path)
{
    const size_t n_routes = sizeof(ROUTES) / sizeof(ROUTES[0]);

    for (size_t i = 0; i < n_routes; i++) {
        if (strcmp(ROUTES[i].path, path) == 0)
            return &ROUTES[i];
    }
    return NULL;
}

// /api/ 아래 경로면 1 (JSON 응답 대상)
static int is_api_path(const char *path)
{
    return strncmp(path, "/api/", 5) == 0;
}

// /api/ 밖의 경로는 화면 파일로 응답, GET만 허용
static int send_static(int fd, const struct eg_http_request *req)
{
    if (strcmp(req->method, "GET") != 0)
        return send_error(fd, req->path, 405, "GET");
    return static_send(fd, g_web_root, req->path);
}

// {"status": true, "data": data} 전송, data 소유권은 이 함수로 넘어옴
static int send_api_ok(int fd, json_object *data)
{
    json_object *root = json_object_new_object();
    json_object_object_add(root, "status", json_object_new_boolean(1));
    json_object_object_add(root, "data", data);

    const char *body = json_object_to_json_string_ext(root,
                                                      JSON_C_TO_STRING_PLAIN);
    http_send(fd, 200, "application/json", body, strlen(body));
    json_object_put(root);
    return 200;
}

// {"status": false, "error": "Not Found"} 전송
static int send_api_error(int fd, int status, const char *allow)
{
    json_object *root = json_object_new_object();
    json_object_object_add(root, "status", json_object_new_boolean(0));
    json_object_object_add(root, "error",
                           json_object_new_string(http_status_text(status)));

    char extra[64];
    const char *extra_header = NULL;
    if (allow != NULL) {
        snprintf(extra, sizeof(extra), "Allow: %s\r\n", allow);
        extra_header = extra;
    }

    const char *body = json_object_to_json_string_ext(root,
                                                      JSON_C_TO_STRING_PLAIN);
    http_send_headers(fd, status, "application/json", extra_header, body,
                      strlen(body));
    json_object_put(root);
    return status;
}

// /api/ 경로는 JSON 형식, 그 외는 텍스트로 오류 응답
static int send_error(int fd, const char *path, int status,
                      const char *allow)
{
    if (is_api_path(path))
        return send_api_error(fd, status, allow);

    http_send_error(fd, status, allow);
    return status;
}

/**
 * GET /api/status, 데몬 가동 여부와 누적 판정 수
 * 대시보드 상단 상태와 요약 수치에 사용
 * data: {"uptime_sec": N, "counts": {"block", "review", "action", "error"}}
 */
static int handle_status(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    (void)req;
    (void)res;
    struct eg_event_counts n;
    event_ring_counts(&n);

    json_object *counts = json_object_new_object();
    json_object_object_add(counts, "block", json_object_new_int64(n.block));
    json_object_object_add(counts, "review", json_object_new_int64(n.review));
    json_object_object_add(counts, "action", json_object_new_int64(n.action));
    json_object_object_add(counts, "error", json_object_new_int64(n.error));

    json_object *data = json_object_new_object();
    json_object_object_add(data, "uptime_sec",
                           json_object_new_int64(time(NULL) - g_started));
    json_object_object_add(data, "counts", counts);
    return send_api_ok(fd, data);
}

/**
 * GET /api/connections, 지금 열려 있는 아웃바운드 연결과 각 판정
 * 대시보드 연결 표를 주기적으로 갱신하는 용도, 끊긴 연결은 포함되지 않음
 * data: [{연결, 프로세스, 판정}, ...]
 * 읽기 잠금 안에서는 JSON 생성만 하고 전송은 잠금 해제 후
 */
static int handle_connections(int fd, const struct eg_http_request *req,
                              struct eg_route_result *res)
{
    (void)req;
    (void)res;
    json_object *list = json_object_new_array();

    conn_state_rdlock();
    int n;
    const struct eg_conn_entry *entries = conn_state_list(&n);
    for (int i = 0; i < n; i++)
        json_object_array_add(list, view_conn(&entries[i]));
    conn_state_unlock();

    return send_api_ok(fd, list);
}

/**
 * GET /api/events?since=N, 지나간 판정과 대응 기록 조회
 * 대시보드 첫 로딩 시 타임라인을 채우고, 이후 실시간 수신은
 * /api/events/stream?since=last_id로 이어 받음
 * data: {"last_id": M, "events": [...]}, since가 없으면 남아 있는 전체
 */
static int handle_events(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    (void)res;
    uint64_t since = 0;
    if (http_query_u64(req->query, "since", &since) < 0)
        return send_api_error(fd, 400, NULL);

    int n = event_ring_read_since(since, g_events, EG_EVENT_RING_SIZE);
    uint64_t last_id = (n > 0) ? g_events[n - 1].id : since;

    json_object *list = json_object_new_array();
    for (int i = 0; i < n; i++)
        json_object_array_add(list, view_event(&g_events[i]));

    json_object *data = json_object_new_object();
    json_object_object_add(data, "last_id", json_object_new_int64(
                                                (int64_t)last_id));
    json_object_object_add(data, "events", list);
    return send_api_ok(fd, data);
}

/**
 * GET /api/events/stream, 새 판정과 대응 이벤트 실시간 수신 (SSE)
 * 대시보드 타임라인 실시간 갱신 용도, 응답 헤더 전송 후 연결 유지
 * 이후 이벤트 전송은 web.c 이벤트 루프가 담당
 * 헤더 전송 실패 시 stream을 0으로 두어 호출자가 연결 종료
 */
static int handle_stream(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    if (sse_resolve_since(req, &res->since) < 0)
        return send_api_error(fd, 400, NULL);

    if (sse_send_headers(fd) == 0)
        res->stream = 1;
    return 200;
}
