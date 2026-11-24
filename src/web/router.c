#include "web/router.h"
#include "core/conn_state.h"
#include "core/event_ring.h"
#include "core/logger.h"

#include <ctype.h>
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/**
 * 처리 함수는 보낸 응답의 상태 코드 반환 (로그용), 쿼리는 req->query
 * 응답을 보내기 전 실패 시 -1 반환, router_dispatch가 500 응답
 */
typedef int (*route_handler)(int fd, const struct eg_http_request *req);

struct route {
    const char *method;
    const char *path;
    route_handler handler;
};

static time_t g_started;
static struct eg_event_record g_events[EG_EVENT_RING_SIZE]; // 웹 스레드 전용

static const struct route *find_route(const char *path);
static int is_api_path(const char *path);
static int send_api_ok(int fd, json_object *data);
static int send_api_error(int fd, int status, const char *allow);
static int send_error(int fd, const char *path, int status,
                      const char *allow);
static int handle_index(int fd, const struct eg_http_request *req);
static int handle_status(int fd, const struct eg_http_request *req);
static int handle_connections(int fd, const struct eg_http_request *req);
static json_object *conn_entry_json(const struct eg_conn_entry *e);
static json_object *iso_time(time_t t);
static int handle_events(int fd, const struct eg_http_request *req);
static int parse_since(const char *query, uint64_t *out);
static json_object *event_json(const struct eg_event_record *r);
static void add_judgement_fields(json_object *obj,
                                 const struct eg_judgement *j);

static const struct route ROUTES[] = {
    { "GET", "/", handle_index },
    { "GET", "/api/status", handle_status },
    { "GET", "/api/connections", handle_connections },
    { "GET", "/api/events", handle_events },
};


void router_init(void)
{
    g_started = time(NULL);
}

int router_dispatch(int fd, const struct eg_http_request *req)
{
    const struct route *r = find_route(req->path);
    if (r == NULL)
        return send_error(fd, req->path, 404, NULL);
    if (strcmp(req->method, r->method) != 0)
        return send_error(fd, req->path, 405, r->method);

    int status = r->handler(fd, req);
    if (status < 0)
        return send_error(fd, req->path, 500, NULL);
    return status;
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

// GET /, 대시보드 화면 자리
static int handle_index(int fd, const struct eg_http_request *req)
{
    (void)req;
    const char *body = "egrixd dashboard (not implemented yet)\n";
    http_send(fd, 200, "text/plain", body, strlen(body));
    return 200;
}

// GET /api/status, data: {"uptime_sec": N}
static int handle_status(int fd, const struct eg_http_request *req)
{
    (void)req;
    json_object *data = json_object_new_object();
    json_object_object_add(data, "uptime_sec",
                           json_object_new_int64(time(NULL) - g_started));
    return send_api_ok(fd, data);
}

/**
 * GET /api/connections, data: [{연결, 프로세스, 판정}, ...]
 * 읽기 잠금 안에서는 JSON 생성만 하고 전송은 잠금 해제 후
 */
static int handle_connections(int fd, const struct eg_http_request *req)
{
    (void)req;
    json_object *list = json_object_new_array();

    conn_state_rdlock();
    int n;
    const struct eg_conn_entry *entries = conn_state_list(&n);
    for (int i = 0; i < n; i++)
        json_object_array_add(list, conn_entry_json(&entries[i]));
    conn_state_unlock();

    return send_api_ok(fd, list);
}

static json_object *conn_entry_json(const struct eg_conn_entry *e)
{
    char local[INET6_ADDRSTRLEN + 8];
    char remote[INET6_ADDRSTRLEN + 8];
    const struct eg_conn *c = &e->conn;
    eg_fmt_endpoint(c->family, &c->laddr, c->lport, local, sizeof(local));
    eg_fmt_endpoint(c->family, &c->raddr, c->rport, remote, sizeof(remote));

    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "pid", json_object_new_int(e->pid));
    json_object_object_add(obj, "process", json_object_new_string(e->comm));
    json_object_object_add(obj, "user", json_object_new_string(e->user));
    json_object_object_add(obj, "exe", json_object_new_string(e->exe));
    json_object_object_add(obj, "local", json_object_new_string(local));
    json_object_object_add(obj, "remote", json_object_new_string(remote));
    add_judgement_fields(obj, &e->judgement);
    json_object_object_add(obj, "first_seen", iso_time(e->first_seen));
    return obj;
}

// ISO 8601 로컬 시각 문자열 "2026-11-24T21:30:00"
static json_object *iso_time(time_t t)
{
    struct tm tm;
    char buf[32];
    localtime_r(&t, &tm);
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
    return json_object_new_string(buf);
}

/**
 * GET /api/events?since=N, data: {"last_id": M, "events": [...]}
 * since가 없으면 남아 있는 전체, 다음 조회는 since=last_id
 */
static int handle_events(int fd, const struct eg_http_request *req)
{
    uint64_t since = 0;
    if (parse_since(req->query, &since) < 0)
        return send_api_error(fd, 400, NULL);

    int n = event_ring_read_since(since, g_events, EG_EVENT_RING_SIZE);
    uint64_t last_id = (n > 0) ? g_events[n - 1].id : since;

    json_object *list = json_object_new_array();
    for (int i = 0; i < n; i++)
        json_object_array_add(list, event_json(&g_events[i]));

    json_object *data = json_object_new_object();
    json_object_object_add(data, "last_id", json_object_new_int64(
                                                (int64_t)last_id));
    json_object_object_add(data, "events", list);
    return send_api_ok(fd, data);
}

// since 쿼리 해석, 없으면 0, 숫자가 아니면 -1
static int parse_since(const char *query, uint64_t *out)
{
    char value[32];
    if (http_query_get(query, "since", value, sizeof(value)) < 0)
        return 0;

    if (value[0] == '\0')
        return -1;
    for (const char *p = value; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p))
            return -1;
    }
    *out = strtoull(value, NULL, 10);
    return 0;
}

static json_object *event_json(const struct eg_event_record *r)
{
    json_object *obj = json_object_new_object();
    json_object_object_add(obj, "id", json_object_new_int64((int64_t)r->id));
    json_object_object_add(obj, "time", iso_time(r->time));
    json_object_object_add(obj, "level",
                           json_object_new_string(log_level_name(r->level)));
    json_object_object_add(obj, "tag", json_object_new_string(r->tag));
    json_object_object_add(obj, "pid", json_object_new_int(r->pid));
    json_object_object_add(obj, "process", json_object_new_string(r->comm));
    json_object_object_add(obj, "user", json_object_new_string(r->user));
    json_object_object_add(obj, "exe", json_object_new_string(r->exe));
    json_object_object_add(obj, "remote", json_object_new_string(r->remote));
    json_object_object_add(obj, "message", json_object_new_string(r->message));

    if (r->has_judgement)
        add_judgement_fields(obj, &r->judgement);
    return obj;
}

static void add_judgement_fields(json_object *obj,
                                 const struct eg_judgement *j)
{
    json_object_object_add(obj, "verdict",
                           json_object_new_string(eg_verdict_str(j->verdict)));
    json_object_object_add(obj, "source", json_object_new_string(j->source));
    json_object_object_add(obj, "confidence",
                           json_object_new_double(j->confidence));
    json_object_object_add(obj, "category",
                           json_object_new_string(j->category));
    json_object_object_add(obj, "signals", json_object_new_string(j->signals));
    json_object_object_add(obj, "reason", json_object_new_string(j->reason));
}
