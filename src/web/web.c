#include "web/web.h"
#include "web/http.h"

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
    g_listen_fd = http_listen(addr, port);
    if (g_listen_fd < 0)
        return -1;

    g_stop = 0;
    if (pthread_create(&g_thread, NULL, web_main, NULL) != 0) {
        close(g_listen_fd);
        g_listen_fd = -1;
        return -1;
    }
    return port;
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

// 요청 읽기 후 고정 응답 전송 (경로 분기는 다음 단계)
static void handle_client(int fd)
{
    char req[EG_WEB_MAX_REQUEST];
    ssize_t n = recv(fd, req, sizeof(req) - 1, 0);
    if (n <= 0)
        return;
    req[n] = '\0';

    const char *body = "hello from egrixd\n";
    http_send(fd, "200 OK", "text/plain", body, strlen(body));
}
