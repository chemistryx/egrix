#include "web/router.h"

#include <json-c/json.h>
#include <stdio.h>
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

static const struct route *find_route(const char *path);
static int is_api_path(const char *path);
static int send_api_ok(int fd, json_object *data);
static int send_api_error(int fd, int status, const char *allow);
static int send_error(int fd, const char *path, int status,
                      const char *allow);
static int handle_index(int fd, const struct eg_http_request *req);
static int handle_status(int fd, const struct eg_http_request *req);

static const struct route ROUTES[] = {
    { "GET", "/", handle_index },
    { "GET", "/api/status", handle_status },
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
