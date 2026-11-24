#include "web/web.h"
#include "core/logger.h"
#include "web/http.h"

#include <errno.h>
#include <json-c/json.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// 처리 함수는 보낸 응답의 상태 코드 반환 (로그용), 쿼리는 req->query
typedef int (*route_handler)(int fd, const struct eg_http_request *req);

struct route {
    const char *method;
    const char *path;
    route_handler handler;
};

static int g_listen_fd = -1;
static pthread_t g_thread;
static volatile int g_stop;
static time_t g_started;

static void *web_main(void *arg);
static void handle_client(int fd);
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


int web_start(const char *addr, uint16_t port)
{
    int bound = -1;

    for (int i = 0; i < EG_WEB_PORT_TRIES && port + i <= 65535; i++) {
        g_listen_fd = http_listen(addr, (uint16_t)(port + i));
        if (g_listen_fd >= 0) {
            bound = port + i;
            break;
        }
        if (errno != EADDRINUSE)
            return -1; // 권한 부족 등 포트를 바꿔도 해결되지 않는 오류
    }
    if (bound < 0)
        return -1;

    g_stop = 0;
    g_started = time(NULL);
    if (pthread_create(&g_thread, NULL, web_main, NULL) != 0) {
        close(g_listen_fd);
        g_listen_fd = -1;
        return -1;
    }
    return bound;
}

void web_stop(void)
{
    if (g_listen_fd < 0)
        return;

    g_stop = 1;
    pthread_join(g_thread, NULL); // 최대 EG_WEB_POLL_MS 대기
    close(g_listen_fd);
    g_listen_fd = -1;
}


/**
 * 접속 대기 루프
 * accept는 접속이 올 때까지 반환하지 않으므로, poll로 일정 시간만 대기하며
 * 종료 요청(g_stop) 확인
 */
static void *web_main(void *arg)
{
    (void)arg;
    struct pollfd pfd = { .fd = g_listen_fd, .events = POLLIN };

    while (!g_stop) {
        int ready = poll(&pfd, 1, EG_WEB_POLL_MS);
        if (ready <= 0)
            continue; // 시간 초과 또는 EINTR

        int client = accept4(g_listen_fd, NULL, NULL, SOCK_CLOEXEC);
        if (client < 0)
            continue;

        handle_client(client);
        close(client);
    }
    return NULL;
}

/**
 * 요청 하나 처리
 * 형식 오류는 4xx, 없는 경로는 404, 메서드가 다르면 405 (Allow 헤더 포함)
 */
static void handle_client(int fd)
{
    struct eg_http_request req;
    int rc = http_read_request(fd, &req);
    if (rc < 0)
        return; // 요청 전에 연결 종료

    if (rc > 0) {
        http_send_error(fd, rc, NULL);
        log_debug("web: invalid request -> %d", rc);
        return;
    }

    int status;
    const struct route *r = find_route(req.path);
    if (r == NULL)
        status = send_error(fd, req.path, 404, NULL);
    else if (strcmp(req.method, r->method) != 0)
        status = send_error(fd, req.path, 405, r->method);
    else
        status = r->handler(fd, &req);
    log_debug("web: %s %s%s%s -> %d", req.method, req.path,
              req.query[0] ? "?" : "", req.query, status);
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

// GET /, 대시보드 화면 자리
static int handle_index(int fd, const struct eg_http_request *req)
{
    (void)req;
    const char *body = "egrixd dashboard (not implemented yet)\n";
    http_send(fd, 200, "text/plain", body, strlen(body));
    return 200;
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

// GET /api/status, data: {"uptime_sec": N}
static int handle_status(int fd, const struct eg_http_request *req)
{
    (void)req;
    json_object *data = json_object_new_object();
    json_object_object_add(data, "uptime_sec",
                           json_object_new_int64(time(NULL) - g_started));
    return send_api_ok(fd, data);
}
