#include "web/web.h"
#include "core/event_ring.h"
#include "core/logger.h"
#include "web/http.h"
#include "web/router.h"
#include "web/sse.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define EG_POLL_LISTEN 0 // pfds[0]: 수신 소켓
#define EG_POLL_NOTIFY 1 // pfds[1]: 이벤트 알림 pipe
#define EG_POLL_FIRST_CLIENT 2
#define EG_STREAM_BATCH 64 // 스트림 전송 시 한 번에 꺼내는 이벤트 수

/**
 * 연결 하나의 상태, fd가 -1이면 빈 칸
 * 요청을 읽는 중이거나(streaming 0), SSE 스트림을 유지하는 중(streaming 1)
 */
struct client {
    int fd;
    char buf[EG_HTTP_MAX_REQUEST]; // 지금까지 받은 요청 ('\0' 종료)
    size_t len;
    long accepted_ms; // 접속 시각 (단조 시계), 요청 시간 제한 기준
    int streaming;
    uint64_t last_id; // 스트림으로 마지막에 보낸 이벤트 id
    long last_write_ms; // 스트림 마지막 전송 시각, ping 간격 기준
};

static int g_listen_fd = -1;
static pthread_t g_thread;
static volatile int g_stop;
static struct client g_clients[EG_WEB_MAX_CLIENTS]; // 웹 스레드 전용
static struct eg_event_record g_batch[EG_STREAM_BATCH]; // 웹 스레드 전용

static void *web_main(void *arg);
static int build_pollfds(struct pollfd *pfds, int *slots);
static void handle_ready(const struct pollfd *pfds, const int *slots, int n);
static void accept_clients(void);
static void read_client(struct client *c);
static void read_stream_client(struct client *c);
static int respond(struct client *c, const struct eg_http_request *req);
static void start_stream(struct client *c, uint64_t since);
static void broadcast_events(void);
static void push_events(struct client *c);
static int send_batch(struct client *c, int n);
static void expire_clients(void);
static void ping_stream(struct client *c, long now);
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
 * poll로 수신 소켓, 이벤트 알림 pipe, 모든 클라이언트 소켓을 함께 감시하고
 * 준비된 소켓만 처리하므로 느린 연결이 다른 연결의 처리를 지연시키지 않음
 */
static void *web_main(void *arg)
{
    (void)arg;
    struct pollfd pfds[EG_POLL_FIRST_CLIENT + EG_WEB_MAX_CLIENTS];
    int slots[EG_POLL_FIRST_CLIENT + EG_WEB_MAX_CLIENTS]; // pfds -> g_clients

    while (!g_stop) {
        int n = build_pollfds(pfds, slots);
        if (poll(pfds, (nfds_t)n, EG_WEB_POLL_MS) > 0)
            handle_ready(pfds, slots, n);
        expire_clients();
    }
    return NULL;
}

// 수신 소켓, 알림 pipe, 열린 클라이언트 순으로 채우고 개수 반환
static int build_pollfds(struct pollfd *pfds, int *slots)
{
    pfds[EG_POLL_LISTEN].fd = g_listen_fd;
    pfds[EG_POLL_LISTEN].events = POLLIN;
    pfds[EG_POLL_NOTIFY].fd = event_ring_notify_fd();
    pfds[EG_POLL_NOTIFY].events = POLLIN;

    int n = EG_POLL_FIRST_CLIENT;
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

// 준비된 소켓 처리, 오류와 끊김(POLLERR, POLLHUP)도 recv로 확인
static void handle_ready(const struct pollfd *pfds, const int *slots, int n)
{
    if (pfds[EG_POLL_LISTEN].revents & POLLIN)
        accept_clients();

    // 알림을 비운 뒤 전송하므로 그 사이 기록된 이벤트는 다음 알림으로 전달
    if (pfds[EG_POLL_NOTIFY].revents & POLLIN) {
        event_ring_drain();
        broadcast_events();
    }

    for (int i = EG_POLL_FIRST_CLIENT; i < n; i++) {
        struct client *c = &g_clients[slots[i]];
        if (pfds[i].revents == 0 || c->fd < 0)
            continue; // broadcast 중 닫힌 연결 포함
        if (c->streaming)
            read_stream_client(c);
        else
            read_client(c);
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

        memset(slot, 0, sizeof(*slot));
        slot->fd = fd;
        slot->accepted_ms = now_ms();
    }
}

/**
 * 받은 만큼 버퍼에 이어 붙이고, 헤더가 다 모였으면 응답
 * 일반 요청은 응답 후 종료, SSE 요청은 스트림으로 전환해 연결 유지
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
        close_client(c);
        return;
    }

    if (respond(c, &req) == 0)
        close_client(c);
}

// 스트림 중 클라이언트가 보낸 데이터는 무시, 연결 종료만 확인
static void read_stream_client(struct client *c)
{
    char buf[256];
    ssize_t n = recv(c->fd, buf, sizeof(buf), 0);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        return;
    if (n <= 0) {
        log_debug("web: stream closed");
        close_client(c);
    }
}

// 반환값: 연결을 유지하면(스트림) 1, 응답 후 종료하면 0
static int respond(struct client *c, const struct eg_http_request *req)
{
    struct eg_route_result res;
    router_dispatch(c->fd, req, &res);
    log_debug("web: %s %s%s%s -> %d%s", req->method, req->path,
              req->query[0] ? "?" : "", req->query, res.status,
              res.stream ? " (stream)" : "");

    if (!res.stream)
        return 0;
    start_stream(c, res.since);
    return 1;
}

// SSE 헤더를 보낸 연결을 스트림으로 전환, 시작 id 이후 밀린 이벤트부터 전송
static void start_stream(struct client *c, uint64_t since)
{
    set_nonblock_cloexec(c->fd);
    c->streaming = 1;
    c->last_id = since;
    c->last_write_ms = now_ms();
    push_events(c);
}

static void broadcast_events(void)
{
    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        if (g_clients[i].fd >= 0 && g_clients[i].streaming)
            push_events(&g_clients[i]);
    }
}

/**
 * 마지막으로 보낸 id 이후 이벤트를 전송
 * 받는 쪽이 느려 한 번에 보내지 못하면 연결 종료
 * (브라우저가 Last-Event-ID로 재접속해 이어 받음)
 */
static void push_events(struct client *c)
{
    int n;
    do {
        n = event_ring_read_since(c->last_id, g_batch, EG_STREAM_BATCH);
        if (send_batch(c, n) < 0) {
            log_debug("web: stream too slow, closed");
            close_client(c);
            return;
        }
    } while (n == EG_STREAM_BATCH); // 더 남아 있을 수 있음
}

// g_batch의 이벤트 n개 전송, 하나라도 실패하면 -1
static int send_batch(struct client *c, int n)
{
    for (int i = 0; i < n; i++) {
        if (sse_send_event(c->fd, &g_batch[i]) < 0)
            return -1;
        c->last_id = g_batch[i].id;
        c->last_write_ms = now_ms();
    }
    return 0;
}

/**
 * 요청 시간 제한 초과 연결 정리, 오래 조용한 스트림에 ping 전송
 * 아무것도 보내지 않은 연결은 브라우저의 미리 연결(preconnect)이므로
 * 응답 없이 종료, 요청 도중 멈춘 연결은 408 응답
 */
static void expire_clients(void)
{
    long now = now_ms();

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        struct client *c = &g_clients[i];
        if (c->fd < 0)
            continue;

        if (c->streaming) {
            ping_stream(c, now);
            continue;
        }

        if (now - c->accepted_ms < EG_WEB_REQUEST_TIMEOUT_MS)
            continue;
        if (c->len > 0) {
            set_blocking_for_send(c->fd);
            http_send_error(c->fd, 408, NULL);
            log_debug("web: invalid request -> 408");
        }
        close_client(c);
    }
}

// 마지막 전송 후 EG_SSE_PING_MS가 지난 스트림에 ping, 실패하면 종료
static void ping_stream(struct client *c, long now)
{
    if (now - c->last_write_ms < EG_SSE_PING_MS)
        return;

    c->last_write_ms = now;
    if (sse_send_ping(c->fd) < 0)
        close_client(c);
}

static void close_client(struct client *c)
{
    if (c->fd < 0)
        return;
    close(c->fd);
    c->fd = -1;
    c->streaming = 0;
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
