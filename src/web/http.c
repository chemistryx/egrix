#include "web/http.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

static int parse_request_line(const char *buf, struct eg_http_request *out);
static int is_method_token(const char *s);
static const char *body_start(const char *buf);
static int read_body(const char *buf, size_t len, struct eg_http_request *out);
static void read_header(const char *buf, const char *name, char *out,
                        size_t size);
static void url_decode(const char *in, size_t len, char *out, size_t size);
static int escaped_byte(const char *p, size_t remain);
static int hex_value(char c);
static int copy_header_value(const char *line, const char *name, char *out,
                             size_t size);
static int send_all(int fd, const char *buf, size_t len);
static int writev_all(int fd, struct iovec *iov, int count);
static int close_keep_errno(int fd);


int http_listen(const char *addr, uint16_t port)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;

    // 종료 직후 재시작해도 TIME_WAIT 상태의 포트에 다시 bind 가능
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port); // 소켓 주소는 네트워크 바이트 순서
    if (inet_pton(AF_INET, addr, &sa.sin_addr) != 1) {
        errno = EINVAL;
        return close_keep_errno(fd);
    }

    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
        listen(fd, EG_HTTP_BACKLOG) < 0)
        return close_keep_errno(fd); // errno 유지, 원인 출력은 호출자 담당
    return fd;
}

int http_parse_request(const char *buf, size_t len,
                       struct eg_http_request *out)
{
    if (body_start(buf) == NULL)
        return EG_HTTP_INCOMPLETE;

    int rc = parse_request_line(buf, out);
    if (rc != 0)
        return rc;

    read_header(buf, "Last-Event-ID:", out->last_event_id,
                sizeof(out->last_event_id));
    read_header(buf, "Cookie:", out->cookie, sizeof(out->cookie));
    return read_body(buf, len, out);
}
int http_send(int fd, int status, const char *content_type,
              const char *body, size_t body_len)
{
    return http_send_headers(fd, status, content_type, NULL, body, body_len);
}

int http_send_headers(int fd, int status, const char *content_type,
                      const char *extra_header, const char *body,
                      size_t body_len)
{
    char head[512];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %zu\r\n"
                     "%s"
                     "Connection: close\r\n"
                     "\r\n",
                     status, http_status_text(status), content_type, body_len,
                     extra_header ? extra_header : "");
    if (n < 0 || (size_t)n >= sizeof(head))
        return -1;

    struct iovec iov[2] = {
        { .iov_base = head, .iov_len = (size_t)n },
        { .iov_base = (void *)body, .iov_len = body_len },
    };
    return writev_all(fd, iov, body_len > 0 ? 2 : 1);
}

int http_send_raw(int fd, const char *buf, size_t len)
{
    return send_all(fd, buf, len);
}

int http_send_nowait(int fd, const char *buf, size_t len)
{
    ssize_t n = send(fd, buf, len, MSG_DONTWAIT | MSG_NOSIGNAL);
    return (n == (ssize_t)len) ? 0 : -1;
}

int http_send_error(int fd, int status, const char *allow)
{
    char body[64];
    int n = snprintf(body, sizeof(body), "%d %s\n", status,
                     http_status_text(status));

    char extra[64];
    const char *extra_header = NULL;
    if (allow != NULL) {
        snprintf(extra, sizeof(extra), "Allow: %s\r\n", allow);
        extra_header = extra;
    }
    return http_send_headers(fd, status, "text/plain", extra_header, body,
                             (size_t)n);
}

int http_query_get(const char *query, const char *key, char *out,
                   size_t size)
{
    size_t key_len = strlen(key);
    const char *p = query;

    while (*p != '\0') {
        size_t pair_len = strcspn(p, "&");
        if (pair_len > key_len && strncmp(p, key, key_len) == 0 &&
            p[key_len] == '=') {
            size_t value_len = pair_len - key_len - 1;
            url_decode(p + key_len + 1, value_len, out, size);
            return 0;
        }
        p += pair_len;
        if (*p == '&')
            p++;
    }
    return -1;
}

int http_query_u64(const char *query, const char *key, uint64_t *out)
{
    char value[32];
    if (http_query_get(query, key, value, sizeof(value)) < 0)
        return 0;
    return http_parse_u64(value, out);
}

int http_cookie_get(const char *cookie, const char *name, char *out,
                    size_t size)
{
    size_t name_len = strlen(name);
    const char *p = cookie;

    while (*p != '\0') {
        while (*p == ' ')
            p++;
        size_t pair_len = strcspn(p, ";");
        if (pair_len > name_len && strncmp(p, name, name_len) == 0 &&
            p[name_len] == '=') {
            size_t value_len = pair_len - name_len - 1;
            snprintf(out, size, "%.*s", (int)value_len, p + name_len + 1);
            return 0;
        }
        p += pair_len;
        if (*p == ';')
            p++;
    }
    return -1;
}

int http_parse_u64(const char *s, uint64_t *out)
{
    if (*s == '\0')
        return -1;
    for (const char *p = s; *p != '\0'; p++) {
        if (!isdigit((unsigned char)*p))
            return -1;
    }
    *out = strtoull(s, NULL, 10);
    return 0;
}

const char *http_status_text(int status)
{
    switch (status) {
    case 200:
        return "OK";
    case 302:
        return "Found";
    case 303:
        return "See Other";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 408:
        return "Request Timeout";
    case 409:
        return "Conflict";
    case 413:
        return "Payload Too Large";
    case 414:
        return "URI Too Long";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    case 503:
        return "Service Unavailable";
    }
    return "Unknown";
}


/**
 * "GET /api/status?x=1 HTTP/1.1" 해석, 경로와 쿼리 문자열 분리
 * 반환값: 성공 0, 형식 오류 400, 경로 과다 414
 */
static int parse_request_line(const char *buf, struct eg_http_request *out)
{
    // 폭 지정은 각 버퍼 크기 - 1 (path는 잘림 여부 확인을 위해 한 칸 여유)
    char method[EG_HTTP_METHOD_LEN];
    char path[EG_HTTP_PATH_LEN + 1];
    char version[16];
    if (sscanf(buf, "%7s %1024s %15s", method, path, version) != 3)
        return 400;

    if (strlen(path) >= EG_HTTP_PATH_LEN)
        return 414;
    if (!is_method_token(method) || path[0] != '/')
        return 400;
    if (strncmp(version, "HTTP/1.", 7) != 0)
        return 400;

    // "?" 자리를 '\0'으로 바꿔 경로와 쿼리로 분리
    const char *query = "";
    char *mark = strchr(path, '?');
    if (mark != NULL) {
        *mark = '\0';
        query = mark + 1;
    }

    // 위에서 길이 확인 완료, '\0'까지 복사
    memcpy(out->method, method, strlen(method) + 1);
    memcpy(out->path, path, strlen(path) + 1);
    memcpy(out->query, query, strlen(query) + 1);
    return 0;
}

// 대문자로만 구성된 메서드 이름이면 1
static int is_method_token(const char *s)
{
    if (*s == '\0')
        return 0;

    for (; *s != '\0'; s++) {
        if (!isupper((unsigned char)*s))
            return 0;
    }
    return 1;
}

/**
 * Content-Length만큼의 본문을 out에 복사, 헤더가 없으면 본문 없음
 * 반환값: 성공 0, 본문 미도착 EG_HTTP_INCOMPLETE, 형식 오류 400, 과다 413
 */
static int read_body(const char *buf, size_t len, struct eg_http_request *out)
{
    out->body[0] = '\0';
    out->body_len = 0;

    char value[32];
    read_header(buf, "Content-Length:", value, sizeof(value));
    if (value[0] == '\0')
        return 0;

    uint64_t n;
    if (http_parse_u64(value, &n) < 0)
        return 400;
    if (n > EG_HTTP_BODY_MAX - 1)
        return 413;

    size_t start = (size_t)(body_start(buf) - buf);
    if (len - start < n)
        return EG_HTTP_INCOMPLETE;

    memcpy(out->body, buf + start, n);
    out->body[n] = '\0';
    out->body_len = n;
    return 0;
}

// 헤더 줄에서 name(예: "Cookie:") 값 찾기, 없으면 빈 문자열
static void read_header(const char *buf, const char *name, char *out,
                        size_t size)
{
    out[0] = '\0';

    // 요청 줄 다음 줄부터 빈 줄(헤더 끝) 전까지
    const char *line = strchr(buf, '\n');
    while (line != NULL && line[1] != '\r' && line[1] != '\n') {
        line++;
        if (copy_header_value(line, name, out, size))
            return;
        line = strchr(line, '\n');
    }
}
// line이 name으로 시작하면(대소문자 무시) 값을 out에 복사 후 1
static int copy_header_value(const char *line, const char *name, char *out,
                             size_t size)
{
    size_t name_len = strlen(name);
    if (strncasecmp(line, name, name_len) != 0)
        return 0;

    const char *value = line + name_len;
    while (*value == ' ')
        value++;
    snprintf(out, size, "%.*s", (int)strcspn(value, "\r\n"), value);
    return 1;
}

// 헤더 끝 빈 줄 다음(본문 시작) 위치, 없으면 NULL (LF만 쓰는 nc 등도 허용)
static const char *body_start(const char *buf)
{
    const char *end = strstr(buf, "\r\n\r\n");
    if (end != NULL)
        return end + 4;

    end = strstr(buf, "\n\n");
    if (end != NULL)
        return end + 2;
    return NULL;
}

// URL 인코딩 해제 ("%41" -> 'A', '+' -> 공백), 잘못된 %는 그대로 복사
static void url_decode(const char *in, size_t len, char *out, size_t size)
{
    size_t o = 0;
    size_t i = 0;

    while (i < len && o + 1 < size) {
        int byte = escaped_byte(in + i, len - i);
        if (byte >= 0) {
            out[o++] = (char)byte;
            i += 3;
            continue;
        }
        out[o++] = (in[i] == '+') ? ' ' : in[i];
        i++;
    }
    out[o] = '\0';
}

// p가 "%XX"(XX는 16진수 두 자리)로 시작하면 그 바이트 값, 아니면 -1
static int escaped_byte(const char *p, size_t remain)
{
    if (remain < 3 || p[0] != '%')
        return -1;

    int hi = hex_value(p[1]);
    int lo = hex_value(p[2]);
    if (hi < 0 || lo < 0)
        return -1;
    return hi * 16 + lo;
}
// 16진수 문자 하나의 값, 16진수가 아니면 -1
static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
// 일부만 전송되는 경우까지 반복, MSG_NOSIGNAL로 끊긴 연결의 SIGPIPE 방지
static int send_all(int fd, const char *buf, size_t len)
{
    size_t done = 0;

    while (done < len) {
        ssize_t n = send(fd, buf + done, len - done, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

// 헤더와 본문을 한 번에 전송, 일부만 전송되면 남은 부분부터 반복
static int writev_all(int fd, struct iovec *iov, int count)
{
    while (count > 0) {
        ssize_t n = writev(fd, iov, count);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;

        while (count > 0 && (size_t)n >= iov->iov_len) {
            n -= (ssize_t)iov->iov_len;
            iov++;
            count--;
        }
        if (count > 0) {
            iov->iov_base = (char *)iov->iov_base + n;
            iov->iov_len -= (size_t)n;
        }
    }
    return 0;
}

// close 중 errno 변경 방지, 항상 -1 반환
static int close_keep_errno(int fd)
{
    int saved = errno;
    close(fd);
    errno = saved;
    return -1;
}
