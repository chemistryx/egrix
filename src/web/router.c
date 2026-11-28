#include "web/router.h"
#include "core/conn_state.h"
#include "core/event_filter.h"
#include "core/event_ring.h"
#include "core/logger.h"
#include "core/review.h"
#include "core/stats.h"
#include "core/version.h"
#include "respond/incident.h"
#include "web/auth.h"
#include "web/sse.h"
#include "web/static.h"
#include "web/view.h"

#include <json-c/json.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define EG_SESSION_COOKIE "egrix_session"
#define EG_LOGIN_PAGE "/login"
#define EG_ASSETS_DIR "/assets/"
#define EG_FAVICON "/favicon.svg"
#define EG_EVENT_PAGE_DEFAULT 50
#define EG_EVENT_PAGE_MAX 200

/**
 * 처리 함수는 보낸 응답의 상태 코드 반환 (로그용), 쿼리는 req->query
 * 응답을 보내기 전 실패 시 -1 반환, router_dispatch가 500 응답
 * 스트림을 여는 처리 함수만 res의 stream, since, filter 설정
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
static int g_monitor;
static struct eg_event_record g_page[EG_EVENT_PAGE_MAX]; // 웹 스레드 전용

static const struct route *find_route(const char *path);
static int is_api_path(const char *path);
static int send_api_ok(int fd, json_object *data);
static int send_api_error(int fd, int status, const char *allow);
static int send_api_fail(int fd, int status, const char *message,
                         const char *allow);
static int send_error(int fd, const char *path, int status,
                      const char *allow);
static int send_static(int fd, const struct eg_http_request *req);
static int is_public_path(const char *path);
static int has_session(const struct eg_http_request *req);
static int deny(int fd, const char *path);
static int send_redirect(int fd, int status, const char *location,
                         const char *cookie);
static int handle_session(int fd, const struct eg_http_request *req,
                          struct eg_route_result *res);
static int handle_login(int fd, const struct eg_http_request *req,
                        struct eg_route_result *res);
static int handle_logout(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_status(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_connections(int fd, const struct eg_http_request *req,
                              struct eg_route_result *res);
static int handle_stats(int fd, const struct eg_http_request *req,
                        struct eg_route_result *res);
static json_object *count_or_null(int value);
static int handle_events(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_stream(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_review(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res);
static int handle_incidents(int fd, const struct eg_http_request *req,
                            struct eg_route_result *res);

static const struct route ROUTES[] = {
    { "GET", "/api/status", handle_status }, // 데몬 상태
    { "GET", "/api/connections", handle_connections }, // 현재 연결 표
    { "GET", "/api/stats", handle_stats }, // 최근 60분 분 단위 통계
    { "GET", "/api/events", handle_events }, // 지나간 이벤트 기록
    { "GET", "/api/incidents", handle_incidents }, // 침해 분석 보고서
    { "GET", "/api/stream", handle_stream }, // 실시간 변경 수신 (SSE)
    { "GET", "/api/session", handle_session }, // 현재 로그인 상태
    { "POST", "/api/review", handle_review }, // REVIEW 연결 허용, 차단 결정
    { "POST", "/api/login", handle_login }, // 로그인 폼 전송
    { "POST", "/api/logout", handle_logout }, // 로그아웃
};


void router_init(const char *web_root, int monitor)
{
    g_started = time(NULL);
    g_monitor = monitor;
    snprintf(g_web_root, sizeof(g_web_root), "%s", web_root);
}

void router_dispatch(int fd, const struct eg_http_request *req,
                     struct eg_route_result *res)
{
    res->status = 0;
    res->stream = 0;
    res->since = 0;
    res->filter.root = -1;

    if (!is_public_path(req->path) && !has_session(req)) {
        res->status = deny(fd, req->path);
        return;
    }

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

json_object *router_status(void)
{
    struct eg_event_counts n;
    event_ring_counts(&n);

    json_object *counts = json_object_new_object();
    json_object_object_add(counts, "block", json_object_new_int64(n.block));
    json_object_object_add(counts, "review", json_object_new_int64(n.review));
    json_object_object_add(counts, "action", json_object_new_int64(n.action));
    json_object_object_add(counts, "error", json_object_new_int64(n.error));

    json_object *data = json_object_new_object();
    json_object_object_add(data, "version", json_object_new_string(EG_VERSION));
    json_object_object_add(data, "mode", json_object_new_string(
                               g_monitor ? "monitor" : "enforcing"));
    json_object_object_add(data, "uptime_sec",
                           json_object_new_int64(time(NULL) - g_started));
    json_object_object_add(data, "counts", counts);
    return data;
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

// 로그인 없이 접근 가능한 경로
static int is_public_path(const char *path)
{
    return strcmp(path, EG_LOGIN_PAGE) == 0 ||
           strcmp(path, "/api/login") == 0 ||
           strcmp(path, "/api/session") == 0 ||
           strcmp(path, EG_FAVICON) == 0 ||
           strncmp(path, EG_ASSETS_DIR, strlen(EG_ASSETS_DIR)) == 0;
}

static int has_session(const struct eg_http_request *req)
{
    char token[EG_AUTH_TOKEN_LEN];
    if (http_cookie_get(req->cookie, EG_SESSION_COOKIE, token,
                        sizeof(token)) < 0)
        return 0;
    return auth_session_valid(token);
}

// 로그인하지 않은 요청: API는 401, 화면은 로그인 화면으로 이동
static int deny(int fd, const char *path)
{
    if (is_api_path(path))
        return send_api_error(fd, 401, NULL);
    return send_redirect(fd, 302, EG_LOGIN_PAGE, NULL);
}

/**
 * status(302, 303) 응답으로 location 이동
 * cookie는 Set-Cookie 값, 없으면 NULL
 */
static int send_redirect(int fd, int status, const char *location,
                         const char *cookie)
{
    char headers[512];
    int n = snprintf(headers, sizeof(headers), "Location: %s\r\n", location);
    if (cookie != NULL)
        snprintf(headers + n, sizeof(headers) - (size_t)n,
                 "Set-Cookie: %s\r\n", cookie);

    http_send_headers(fd, status, "text/plain", headers, "", 0);
    return status;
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
    return send_api_fail(fd, status, http_status_text(status), allow);
}

// {"status": false, "error": message} 응답, allow가 있으면 Allow 헤더 추가
static int send_api_fail(int fd, int status, const char *message,
                         const char *allow)
{
    json_object *root = json_object_new_object();
    json_object_object_add(root, "status", json_object_new_boolean(0));
    json_object_object_add(root, "error", json_object_new_string(message));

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

// GET /api/status, 데몬 가동 시간과 누적 판정 수 조회
static int handle_status(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    (void)req;
    (void)res;
    return send_api_ok(fd, router_status());
}

/**
 * GET /api/connections, 지금 열려 있는 아웃바운드 연결과 각 판정
 * 이후 변경은 /api/stream의 connections 이벤트로 수신, 끊긴 연결은 제외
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
 * GET /api/stats, 최근 60분의 분 단위 통계 (오래된 분부터, 마지막이 현재 분)
 * data: {"minutes": [{"t": 분 시작 Unix 시각, "allow", "review", "block",
 *   "conns", "pending"}, ...]}
 * conns, pending은 그 분의 최댓값, 기록이 없는 분은 null
 */
static int handle_stats(int fd, const struct eg_http_request *req,
                        struct eg_route_result *res)
{
    (void)req;
    (void)res;
    struct eg_stats_minute minutes[EG_STATS_MINUTES];
    stats_read(minutes);

    json_object *list = json_object_new_array();
    for (int i = 0; i < EG_STATS_MINUTES; i++) {
        const struct eg_stats_minute *m = &minutes[i];
        json_object *obj = json_object_new_object();
        json_object_object_add(obj, "t", json_object_new_int64(m->start));
        json_object_object_add(obj, "allow", json_object_new_int64(m->allow));
        json_object_object_add(obj, "review",
                               json_object_new_int64(m->review));
        json_object_object_add(obj, "block", json_object_new_int64(m->block));
        json_object_object_add(obj, "conns", count_or_null(m->conns));
        json_object_object_add(obj, "pending", count_or_null(m->pending));
        json_object_array_add(list, obj);
    }

    json_object *data = json_object_new_object();
    json_object_object_add(data, "minutes", list);
    return send_api_ok(fd, data);
}

/**
 * GET /api/events, 지나간 판정과 대응 기록을 최신 순으로 조회
 * before가 없으면 최신부터, 다음 페이지는 받은 마지막 id를 before로 지정
 * limit 기본 50, 최대 200 (넘으면 200으로 줄임)
 * filter는 core/event_filter 식, 문법 오류는 400과 오류 위치 문구
 * data: {"last_id": 최신 id, "has_more": 더 오래된 기록 여부, "events": [...]}
 * 실시간 수신은 /api/stream?since=last_id로 이어 받음
 */
static int handle_events(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    (void)res;
    uint64_t before = 0;
    uint64_t limit = EG_EVENT_PAGE_DEFAULT;
    if (http_query_u64(req->query, "before", &before) < 0 ||
        http_query_u64(req->query, "limit", &limit) < 0 || limit == 0)
        return send_api_error(fd, 400, NULL);
    if (limit > EG_EVENT_PAGE_MAX)
        limit = EG_EVENT_PAGE_MAX;

    // 최대 길이보다 1자 큰 버퍼로 읽어 너무 긴 식 판별
    char text[EG_FILTER_MAX_LEN + 2] = "";
    http_query_get(req->query, "filter", text, sizeof(text));

    struct eg_event_filter filter;
    char err[EG_FILTER_ERR_LEN];
    if (event_filter_parse(text, &filter, err, sizeof(err)) < 0)
        return send_api_fail(fd, 400, err, NULL);

    uint64_t last_id;
    int has_more;
    int n = event_ring_read_before(&filter, before, g_page, (int)limit,
                                   &last_id, &has_more);

    json_object *list = json_object_new_array();
    for (int i = 0; i < n; i++)
        json_object_array_add(list, view_event(&g_page[i]));

    json_object *data = json_object_new_object();
    json_object_object_add(data, "last_id", json_object_new_int64(
                                                (int64_t)last_id));
    json_object_object_add(data, "has_more",
                           json_object_new_boolean(has_more));
    json_object_object_add(data, "events", list);
    return send_api_ok(fd, data);
}

/**
 * GET /api/stream?since=N&filter=F, 실시간 변경 수신 (SSE)
 * 응답 헤더 전송 후 연결 유지, 이후 전송은 web.c 이벤트 루프가 담당
 * filter는 events에만 적용, 문법 오류는 400
 * 헤더 전송 실패 시 stream을 0으로 두어 호출자가 연결 종료
 */
/**
 * GET /api/incidents, 최근 침해 분석 보고서 요약 목록 (최신 순)
 * GET /api/incidents?id=N, 보고서 하나 전체 (없으면 404)
 * 이후 생성, 분석 완료는 /api/stream의 incidents 이벤트로 수신
 */
static int handle_incidents(int fd, const struct eg_http_request *req,
                            struct eg_route_result *res)
{
    (void)res;
    uint64_t id = 0;
    if (http_query_u64(req->query, "id", &id) < 0)
        return send_api_error(fd, 400, NULL);
    if (id == 0)
        return send_api_ok(fd, incident_list());

    json_object *obj = incident_get(id);
    if (obj == NULL)
        return send_api_error(fd, 404, NULL);
    return send_api_ok(fd, obj);
}

static int handle_stream(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    if (sse_resolve_since(req, &res->since) < 0)
        return send_api_error(fd, 400, NULL);

    char text[EG_FILTER_MAX_LEN + 2] = "";
    http_query_get(req->query, "filter", text, sizeof(text));
    char err[EG_FILTER_ERR_LEN];
    if (event_filter_parse(text, &res->filter, err, sizeof(err)) < 0)
        return send_api_fail(fd, 400, err, NULL);

    if (sse_send_headers(fd) == 0)
        res->stream = 1;
    return 200;
}

/**
 * GET /api/session, 현재 요청의 로그인 상태 (로그인 없이 접근 가능)
 * data: {"user": 로그인한 아이디, 로그인하지 않았으면 null}
 */
static int handle_session(int fd, const struct eg_http_request *req,
                          struct eg_route_result *res)
{
    (void)res;
    json_object *data = json_object_new_object();
    json_object *user = NULL;
    if (has_session(req))
        user = json_object_new_string(auth_user());
    json_object_object_add(data, "user", user);
    return send_api_ok(fd, data);
}

/**
 * POST /api/login, 로그인 폼(user, password) 확인
 * 성공하면 세션 쿠키와 함께 대시보드로, 실패하면 로그인 화면으로 이동
 */
static int handle_login(int fd, const struct eg_http_request *req,
                        struct eg_route_result *res)
{
    (void)res;
    char user[EG_AUTH_FIELD_LEN] = "";
    char password[EG_AUTH_FIELD_LEN] = "";
    http_query_get(req->body, "user", user, sizeof(user));
    http_query_get(req->body, "password", password, sizeof(password));

    char token[EG_AUTH_TOKEN_LEN];
    enum eg_login_result rc = auth_login(user, password, token);
    explicit_bzero(password, sizeof(password));

    if (rc == EG_LOGIN_LOCKED)
        return send_redirect(fd, 303, EG_LOGIN_PAGE "?error=locked", NULL);
    if (rc == EG_LOGIN_FAIL)
        return send_redirect(fd, 303, EG_LOGIN_PAGE "?error=1", NULL);

    char cookie[256];
    snprintf(cookie, sizeof(cookie),
             "%s=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%d",
             EG_SESSION_COOKIE, token, EG_AUTH_SESSION_SEC);
    explicit_bzero(token, sizeof(token));
    log_info("web: dashboard login (user %s)", user);
    return send_redirect(fd, 303, "/", cookie);
}

// POST /api/logout, 세션 삭제와 쿠키 만료 후 로그인 화면으로 이동
static int handle_logout(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    (void)res;
    char token[EG_AUTH_TOKEN_LEN];
    if (http_cookie_get(req->cookie, EG_SESSION_COOKIE, token,
                        sizeof(token)) == 0)
        auth_logout(token);

    return send_redirect(fd, 303, EG_LOGIN_PAGE,
                         EG_SESSION_COOKIE "=; Path=/; HttpOnly; "
                         "SameSite=Strict; Max-Age=0");
}

// 음수(기록 없음)면 JSON null
static json_object *count_or_null(int value)
{
    if (value < 0)
        return NULL;
    return json_object_new_int(value);
}

/**
 * POST /api/review, 폼(id=연결 id, action=allow|block)으로 REVIEW 연결 결정
 * 성공 {"status": true, "data": {}}, 닫힌 연결 404, REVIEW가 아니면 409
 */
static int handle_review(int fd, const struct eg_http_request *req,
                         struct eg_route_result *res)
{
    (void)res;
    uint64_t id = 0;
    char action[8] = "";
    if (http_query_u64(req->body, "id", &id) < 0 || id == 0)
        return send_api_fail(fd, 400, "invalid id", NULL);
    http_query_get(req->body, "action", action, sizeof(action));

    int allow = strcmp(action, "allow") == 0;
    if (!allow && strcmp(action, "block") != 0)
        return send_api_fail(fd, 400, "action must be allow or block", NULL);

    const char *who = auth_user();
    switch (review_decide((unsigned long)id, allow, who)) {
    case EG_REVIEW_OK:
        break;
    case EG_REVIEW_NOT_FOUND:
        return send_api_fail(fd, 404, "connection already closed", NULL);
    case EG_REVIEW_NOT_AWAITING:
        return send_api_fail(fd, 409, "connection is not awaiting review",
                             NULL);
    case EG_REVIEW_QUEUE_FULL:
        return send_api_fail(fd, 503, "block queue full, try again", NULL);
    }

    log_info("web: review %s (connection %llu, user %s)", action,
             (unsigned long long)id, who);
    return send_api_ok(fd, json_object_new_object());
}
