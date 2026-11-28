#include "web/sse.h"
#include "core/event_match.h"
#include "core/event_ring.h"
#include "web/router.h"
#include "web/view.h"

#include <stdio.h>

#define EG_SSE_BATCH 64 // 이벤트 기록을 한 번에 꺼내는 수

static struct eg_event_record g_batch[EG_SSE_BATCH]; // 웹 스레드 전용

static void sync_conn(enum eg_conn_change change, unsigned long id,
                      const struct eg_conn_entry *e, void *ctx);
static int send_event(struct eg_sse_stream *s,
                      const struct eg_event_record *r);
static int format(char *buf, size_t size, const char *event, uint64_t id,
                  json_object *data);


int sse_resolve_since(const struct eg_http_request *req, uint64_t *since)
{
    uint64_t last = event_ring_last_id();
    *since = last;

    int rc;
    if (req->last_event_id[0] != '\0')
        rc = http_parse_u64(req->last_event_id, since);
    else
        rc = http_query_u64(req->query, "since", since);
    if (rc < 0)
        return -1;

    // 마지막 id보다 크면 데몬 재시작 전의 id이므로 남아 있는 처음부터 전송
    if (*since > last)
        *since = 0;
    return 0;
}

int sse_send_headers(int fd)
{
    // 끝이 없는 응답이므로 Content-Length 없이 연결 유지
    char head[256];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 200 OK\r\n"
                     "Content-Type: text/event-stream\r\n"
                     "Cache-Control: no-cache\r\n"
                     "Connection: keep-alive\r\n"
                     "\r\n"
                     "retry: %d\n\n",
                     EG_SSE_RETRY_MS);
    return http_send_raw(fd, head, (size_t)n);
}

int sse_start(struct eg_sse_stream *s, int fd, uint64_t since,
              const struct eg_event_filter *filter)
{
    s->fd = fd;
    s->live = 0;
    s->last_id = since;
    s->filter = *filter;

    if (sse_send_status(s) < 0)
        return -1;

    conn_watch_snapshot(sync_conn, s);
    if (s->fd < 0)
        return -1; // sync_conn에서 전송 실패

    if (sse_push_events(s) < 0)
        return -1;
    s->live = 1;
    return 0;
}

int sse_push_events(struct eg_sse_stream *s)
{
    int n;
    do {
        n = event_ring_read_since(s->last_id, g_batch, EG_SSE_BATCH);
        for (int i = 0; i < n; i++) {
            const struct eg_event_record *r = &g_batch[i];
            if (event_match(&s->filter, r) && send_event(s, r) < 0)
                return -1;
            s->last_id = r->id;
        }
    } while (n == EG_SSE_BATCH); // 더 남아 있을 수 있음
    return 0;
}

int sse_send_status(struct eg_sse_stream *s)
{
    char buf[EG_SSE_MESSAGE_MAX];
    json_object *data = router_status();
    int len = format(buf, sizeof(buf), "status", 0, data);
    json_object_put(data);
    if (len < 0)
        return -1;
    return sse_send(s, buf, len);
}

int sse_format_conn(char *buf, size_t size, enum eg_conn_change change,
                    unsigned long id, const struct eg_conn_entry *e)
{
    static const char *const TYPES[] = {
        [EG_CONN_ADDED] = "added",
        [EG_CONN_MODIFIED] = "modified",
        [EG_CONN_REMOVED] = "removed",
    };

    json_object *data = json_object_new_object();
    json_object_object_add(data, "type",
                           json_object_new_string(TYPES[change]));
    if (change == EG_CONN_REMOVED)
        json_object_object_add(data, "id", json_object_new_int64((int64_t)id));
    else
        json_object_object_add(data, "conn", view_conn(e));

    int len = format(buf, size, "connections", 0, data);
    json_object_put(data);
    return len;
}

int sse_format_incident(char *buf, size_t size, json_object *summary)
{
    return format(buf, size, "incidents", 0, summary);
}

int sse_send(struct eg_sse_stream *s, const char *buf, int len)
{
    if (s->live)
        return http_send_nowait(s->fd, buf, (size_t)len);
    return http_send_raw(s->fd, buf, (size_t)len);
}


// 새 스트림 하나에 연결 전송 (conn_watch_snapshot 콜백), 실패하면 fd를 -1로
static void sync_conn(enum eg_conn_change change, unsigned long id,
                      const struct eg_conn_entry *e, void *ctx)
{
    struct eg_sse_stream *s = ctx;
    if (s->fd < 0)
        return;

    char buf[EG_SSE_MESSAGE_MAX];
    int len = sse_format_conn(buf, sizeof(buf), change, id, e);
    if (len >= 0 && sse_send(s, buf, len) < 0)
        s->fd = -1;
}

static int send_event(struct eg_sse_stream *s,
                      const struct eg_event_record *r)
{
    char buf[EG_SSE_MESSAGE_MAX];
    json_object *data = view_event(r);
    int len = format(buf, sizeof(buf), "events", r->id, data);
    json_object_put(data);
    if (len < 0)
        return -1;
    return sse_send(s, buf, len);
}

// 메시지 하나를 buf에 작성, id가 0이면 id 줄 생략, buf가 부족하면 -1
static int format(char *buf, size_t size, const char *event, uint64_t id,
                  json_object *data)
{
    // JSON 문자열의 줄바꿈은 이스케이프되므로 data 한 줄로 전송 가능
    const char *json = json_object_to_json_string_ext(data,
                                                      JSON_C_TO_STRING_PLAIN);
    int n;
    if (id != 0)
        n = snprintf(buf, size, "event: %s\nid: %llu\ndata: %s\n\n", event,
                     (unsigned long long)id, json);
    else
        n = snprintf(buf, size, "event: %s\ndata: %s\n\n", event, json);

    if (n < 0 || (size_t)n >= size)
        return -1;
    return n;
}
