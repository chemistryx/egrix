#include "web/web.h"
#include "core/event_ring.h"
#include "core/logger.h"
#include "core/notify.h"
#include "respond/incident.h"
#include "web/conn_watch.h"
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
#define EG_POLL_NOTIFY 1 // pfds[1]: core/notify 알림 pipe
#define EG_POLL_FIRST_CLIENT 2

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
    struct eg_sse_stream sse; // streaming 1일 때 사용
    long last_status_ms; // 스트림 마지막 status 전송 시각
};

static int g_listen_fd = -1;
static pthread_t g_thread;
static volatile int g_stop;
static int g_running; // 웹 스레드 실행 중 여부
static struct client g_clients[EG_WEB_MAX_CLIENTS]; // 웹 스레드 전용
static struct eg_event_counts g_sent_counts; // 스트림에 마지막으로 알린 누적 수
static uint64_t g_sent_incident_seq; // 스트림에 마지막으로 알린 보고서 변경 번호

static void *web_main(void *arg);
static int build_pollfds(struct pollfd *pfds, int *slots);
static void handle_ready(const struct pollfd *pfds, const int *slots, int n);
static void accept_clients(void);
static void read_client(struct client *c);
static void read_stream_client(struct client *c);
static int respond(struct client *c, const struct eg_http_request *req);
static void start_stream(struct client *c, const struct eg_route_result *res);
static void handle_notify(int kinds);
static void broadcast_events(void);
static void broadcast_status(void);
static void broadcast_incidents(void);
static void broadcast_conn(enum eg_conn_change change, unsigned long id,
                           const struct eg_conn_entry *e, void *ctx);
static int send_status(struct client *c);
static void drop_stream(struct client *c);
static void expire_clients(void);
static void close_client(struct client *c);
static void set_nonblock_cloexec(int fd);
static void set_blocking_for_send(int fd);
static long now_ms(void);


int web_listen(const char *addr, uint16_t port)
{
    g_listen_fd = http_listen(addr, port);
    if (g_listen_fd < 0)
        return -1;

    // accept가 대기 없이 반환하도록 수신 소켓도 논블로킹
    fcntl(g_listen_fd, F_SETFL, fcntl(g_listen_fd, F_GETFL) | O_NONBLOCK);
    return 0;
}

int web_start(const char *web_root, int dry_run)
{
    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++)
        g_clients[i].fd = -1;

    router_init(web_root, dry_run);
    g_stop = 0;
    if (pthread_create(&g_thread, NULL, web_main, NULL) != 0)
        return -1;
    g_running = 1;
    return 0;
}

void web_stop(void)
{
    if (!g_running)
        return;

    g_stop = 1;
    pthread_join(g_thread, NULL); // 최대 EG_WEB_POLL_MS 대기
    g_running = 0;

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
    pfds[EG_POLL_NOTIFY].fd = notify_fd();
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

    // 알림을 비운 뒤 전송하므로 그 사이 생긴 변경은 다음 알림으로 전달
    if (pfds[EG_POLL_NOTIFY].revents & POLLIN)
        handle_notify(notify_drain());

    for (int i = EG_POLL_FIRST_CLIENT; i < n; i++) {
        struct client *c = &g_clients[slots[i]];
        if (pfds[i].revents == 0 || c->fd < 0)
            continue; // broadcast 중 닫힌 연결도 건너뜀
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
    int rc = http_parse_request(c->buf, c->len, &req);
    if (rc == EG_HTTP_INCOMPLETE && c->len < sizeof(c->buf) - 1)
        return; // 나머지 조각 대기
    if (rc == EG_HTTP_INCOMPLETE)
        rc = 431; // 버퍼가 가득 찼지만 요청 끝 없음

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
    start_stream(c, &res);
    return 1;
}

// SSE 헤더를 보낸 연결에 현재 상태를 보낸 뒤 스트림으로 전환
static void start_stream(struct client *c, const struct eg_route_result *res)
{
    c->last_status_ms = now_ms();
    if (sse_start(&c->sse, c->fd, res->since, &res->filter) < 0) {
        drop_stream(c);
        return;
    }

    set_nonblock_cloexec(c->fd);
    c->streaming = 1;
}

static void handle_notify(int kinds)
{
    if (kinds & EG_NOTIFY_EVENTS) {
        broadcast_events();
        broadcast_status();
    }
    if (kinds & EG_NOTIFY_CONNS)
        conn_watch_update(broadcast_conn, NULL);
    if (kinds & EG_NOTIFY_INCIDENTS)
        broadcast_incidents();
}

static void broadcast_events(void)
{
    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        struct client *c = &g_clients[i];
        if (c->fd >= 0 && c->streaming && sse_push_events(&c->sse) < 0)
            drop_stream(c);
    }
}

// 누적 수가 마지막으로 알린 값과 다를 때만 전송
static void broadcast_status(void)
{
    struct eg_event_counts now;
    event_ring_counts(&now);
    if (memcmp(&now, &g_sent_counts, sizeof(now)) == 0)
        return;
    g_sent_counts = now;

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        struct client *c = &g_clients[i];
        if (c->fd >= 0 && c->streaming && send_status(c) < 0)
            drop_stream(c);
    }
}

// 마지막으로 알린 뒤 생성, 갱신된 보고서 요약을 모든 스트림에 전송
static void broadcast_incidents(void)
{
    json_object *changes = incident_changes(g_sent_incident_seq,
                                            &g_sent_incident_seq);
    size_t n = json_object_array_length(changes);
    for (size_t k = 0; k < n; k++) {
        char buf[EG_SSE_MESSAGE_MAX];
        int len = sse_format_incident(buf, sizeof(buf),
                                      json_object_array_get_idx(changes, k));
        if (len < 0)
            continue;

        for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
            struct client *c = &g_clients[i];
            if (c->fd >= 0 && c->streaming && sse_send(&c->sse, buf, len) < 0)
                drop_stream(c);
        }
    }
    json_object_put(changes);
}

// 연결 변경 하나를 모든 스트림에 전송 (conn_watch_update 콜백)
static void broadcast_conn(enum eg_conn_change change, unsigned long id,
                           const struct eg_conn_entry *e, void *ctx)
{
    (void)ctx;
    char buf[EG_SSE_MESSAGE_MAX];
    int len = sse_format_conn(buf, sizeof(buf), change, id, e);
    if (len < 0)
        return;

    for (int i = 0; i < EG_WEB_MAX_CLIENTS; i++) {
        struct client *c = &g_clients[i];
        if (c->fd >= 0 && c->streaming && sse_send(&c->sse, buf, len) < 0)
            drop_stream(c);
    }
}

static int send_status(struct client *c)
{
    c->last_status_ms = now_ms();
    return sse_send_status(&c->sse);
}

static void drop_stream(struct client *c)
{
    log_debug("web: stream too slow, closed");
    close_client(c);
}

/**
 * 요청 시간 제한 초과 연결 정리, 스트림에는 EG_SSE_STATUS_MS마다 status 전송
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
            if (now - c->last_status_ms >= EG_SSE_STATUS_MS &&
                send_status(c) < 0)
                drop_stream(c);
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
