#include "web/web.h"
#include "core/logger.h"
#include "web/http.h"
#include "web/router.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

// 연결 하나의 상태, fd가 -1이면 빈 칸
struct client {
    int fd;
    char buf[EG_HTTP_MAX_REQUEST]; // 지금까지 받은 요청 ('\0' 종료)
    size_t len;
    long accepted_ms; // 접속 시각 (단조 시계), 요청 시간 제한 기준
};

static int g_listen_fd = -1;
static pthread_t g_thread;
static volatile int g_stop;
static struct client g_clients[EG_WEB_MAX_CLIENTS]; // 웹 스레드 전용

static void *web_main(void *arg);
static int build_pollfds(struct pollfd *pfds, int *slots);
static void handle_ready(const struct pollfd *pfds, const int *slots, int n);
static void accept_clients(void);
static void read_client(struct client *c);
static void respond(struct client *c, const struct eg_http_request *req);
static void expire_clients(void);
static void close_client(struct client *c);
static void set_nonblock_cloexec(int fd);
static void set_blocking_for_send(int fd);
static long now_ms(void);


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

    // accept가 대기 없이 반환하도록 수신 소켓도 논블로킹
    fcntl(g_listen_fd, F_SETFL, fcntl(g_listen_fd, F_GETFL) | O_NONBLOCK);

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++)
        g_clients[i].fd = -1;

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

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++)
        close_client(&g_clients[i]);
    close(g_listen_fd);
    g_listen_fd = -1;
}


/**
 * 이벤트 루프
 * poll로 수신 소켓과 모든 클라이언트 소켓을 함께 감시하고
 * 준비된 소켓만 처리하므로 느린 연결이 다른 연결의 처리를 지연시키지 않음
 */
static void *web_main(void *arg)
{
    (void)arg;
    struct pollfd pfds[1 + EG_WEB_MAX_CLIENTS];
    int slots[1 + EG_WEB_MAX_CLIENTS]; // pfds 인덱스 -> g_clients 인덱스

    while (!g_stop) {
        int n = build_pollfds(pfds, slots);
        if (poll(pfds, (nfds_t)n, EG_WEB_POLL_MS) > 0)
            handle_ready(pfds, slots, n);
        expire_clients();
    }
    return NULL;
}

// pfds[0]은 수신 소켓, 그 뒤는 열린 클라이언트, 개수 반환
static int build_pollfds(struct pollfd *pfds, int *slots)
{
    int n = 0;
    pfds[n].fd = g_listen_fd;
    pfds[n].events = POLLIN;
    n++;

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        if (g_clients[i].fd < 0)
            continue;
        pfds[n].fd = g_clients[i].fd;
        pfds[n].events = POLLIN;
        slots[n] = i;
        n++;
    }
    return n;
}

// 준비된 소켓 처리, 오류와 끊김(POLLERR, POLLHUP)도 read_client의 recv로 확인
static void handle_ready(const struct pollfd *pfds, const int *slots, int n)
{
    if (pfds[0].revents & POLLIN)
        accept_clients();

    for (int i = 1; i < n; i++) {
        if (pfds[i].revents != 0)
            read_client(&g_clients[slots[i]]);
    }
}

// 대기 중인 접속을 모두 받아 빈 칸에 등록, 칸이 없으면 즉시 종료
static void accept_clients(void)
{
    for (;;) {
        int fd = accept(g_listen_fd, NULL, NULL);
        if (fd < 0)
            return; // EAGAIN: 대기 중인 접속 없음
        set_nonblock_cloexec(fd);

        struct client *slot = NULL;
        for (int i = 0; i < EG_WEB_MAX_CLIENTS && slot == NULL; i++) {
            if (g_clients[i].fd < 0)
                slot = &g_clients[i];
        }

        if (slot == NULL) {
            log_warn("web: too many connections, dropped");
            close(fd);
            continue;
        }

        slot->fd = fd;
        slot->len = 0;
        slot->buf[0] = '\0';
        slot->accepted_ms = now_ms();
    }
}

/**
 * 받은 만큼 버퍼에 이어 붙이고, 헤더가 다 모였으면 응답
 * 요청 하나만 처리하므로 응답 후 또는 오류 시 연결 종료
 */
static void read_client(struct client *c)
{
    size_t room = sizeof(c->buf) - 1 - c->len;
    ssize_t n = recv(c->fd, c->buf + c->len, room, 0);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        return;
    if (n <= 0) {
        close_client(c); // 오류 또는 상대가 연결 종료
        return;
    }

    c->len += (size_t)n;
    c->buf[c->len] = '\0';

    struct eg_http_request req;
    int rc = http_parse_request(c->buf, &req);
    if (rc == EG_HTTP_INCOMPLETE && c->len < sizeof(c->buf) - 1)
        return; // 나머지 조각 대기
    if (rc == EG_HTTP_INCOMPLETE)
        rc = 431; // 버퍼가 찼는데도 헤더 끝 없음

    set_blocking_for_send(c->fd);
    if (rc != 0) {
        http_send_error(c->fd, rc, NULL);
        log_debug("web: invalid request -> %d", rc);
    } else {
        respond(c, &req);
    }
    close_client(c);
}

static void respond(struct client *c, const struct eg_http_request *req)
{
    int status = router_dispatch(c->fd, req);
    log_debug("web: %s %s%s%s -> %d", req->method, req->path,
              req->query[0] ? "?" : "", req->query, status);
}

/**
 * 요청 시간 제한 초과 연결 정리
 * 아무것도 보내지 않은 연결은 브라우저의 미리 연결(preconnect)이므로
 * 응답 없이 종료, 요청 도중 멈춘 연결은 408 응답
 */
static void expire_clients(void)
{
    long now = now_ms();

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        struct client *c = &g_clients[i];
        if (c->fd < 0 || now - c->accepted_ms < EG_WEB_REQUEST_TIMEOUT_MS)
            continue;

        if (c->len > 0) {
            set_blocking_for_send(c->fd);
            http_send_error(c->fd, 408, NULL);
            log_debug("web: invalid request -> 408");
        }
        close_client(c);
    }
}

static void close_client(struct client *c)
{
    if (c->fd < 0)
        return;
    close(c->fd);
    c->fd = -1;
}

// 이벤트 루프용 논블로킹, exec된 자식(nft)으로 상속 방지
static void set_nonblock_cloexec(int fd)
{
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}

/**
 * 응답은 크기가 작아 한 번에 전송, 논블로킹을 해제하고 전송 시간 제한 설정
 * 수신을 멈춘 클라이언트로 인한 웹 스레드 대기는 최대 EG_WEB_SEND_TIMEOUT_SEC
 */
static void set_blocking_for_send(int fd)
{
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);

    struct timeval tv = { .tv_sec = EG_WEB_SEND_TIMEOUT_SEC, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

// 단조 시계 기준 밀리초 (시스템 시각 변경에 영향받지 않음)
static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}
