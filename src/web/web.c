#include "web/web.h"
#include "core/logger.h"
#include "web/http.h"
#include "web/router.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int g_listen_fd = -1;
static pthread_t g_thread;
static volatile int g_stop;

static void *web_main(void *arg);
static void handle_client(int fd);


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

    router_init();
    g_stop = 0;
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

// 요청 하나 처리, 형식 오류는 4xx, 정상 요청은 router로 전달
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

    int status = router_dispatch(fd, &req);
    log_debug("web: %s %s%s%s -> %d", req.method, req.path,
              req.query[0] ? "?" : "", req.query, status);
}
