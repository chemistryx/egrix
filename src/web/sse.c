#include "web/sse.h"
#include "web/view.h"

#include <stdio.h>

#define EG_SSE_EVENT_MAX 8192 // 이벤트 하나의 전송 크기 상한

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

int sse_send_event(int fd, const struct eg_event_record *r)
{
    json_object *obj = view_event(r);
    const char *json = json_object_to_json_string_ext(obj,
                                                      JSON_C_TO_STRING_PLAIN);

    // JSON 문자열의 줄바꿈은 이스케이프되므로 data 한 줄로 전송 가능
    char buf[EG_SSE_EVENT_MAX];
    int n = snprintf(buf, sizeof(buf), "id: %llu\ndata: %s\n\n",
                     (unsigned long long)r->id, json);
    json_object_put(obj);

    if (n < 0 || (size_t)n >= sizeof(buf))
        return -1;
    return http_send_nowait(fd, buf, (size_t)n);
}

int sse_send_ping(int fd)
{
    static const char ping[] = ": ping\n\n";
    return http_send_nowait(fd, ping, sizeof(ping) - 1);
}

