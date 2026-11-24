#include "web/http.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static int parse_request_line(const char *buf, struct eg_http_request *out);
static int is_method_token(const char *s);
static const char *header_end(const char *buf);
static int send_all(int fd, const char *buf, size_t len);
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
        return close_keep_errno(fd); // 호출자가 EADDRINUSE 여부 확인
    return fd;
}

/**
 * TCP는 요청을 여러 조각으로 나눠 전달할 수 있으므로
 * 헤더 끝이 보일 때까지 recv 반복
 */
int http_read_request(int fd, struct eg_http_request *out)
{
    struct timeval tv = { .tv_sec = EG_HTTP_RECV_TIMEOUT_SEC, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char buf[EG_HTTP_MAX_REQUEST];
    size_t len = 0;
    buf[0] = '\0';

    while (header_end(buf) == NULL) {
        if (len >= sizeof(buf) - 1)
            return 431;

        ssize_t n = recv(fd, buf + len, sizeof(buf) - 1 - len, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return (len == 0) ? -1 : 408; // SO_RCVTIMEO 초과
        if (n <= 0)
            return -1; // 오류 또는 상대가 연결 종료

        len += (size_t)n;
        buf[len] = '\0';
    }
    return parse_request_line(buf, out);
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

    if (send_all(fd, head, (size_t)n) < 0)
        return -1;
    return send_all(fd, body, body_len);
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

const char *http_status_text(int status)
{
    switch (status) {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 408:
        return "Request Timeout";
    case 414:
        return "URI Too Long";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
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
    if (sscanf(buf, "%7s %256s %15s", method, path, version) != 3)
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

// 헤더 끝(빈 줄) 위치, 없으면 NULL (nc 등 LF만 쓰는 클라이언트도 허용)
static const char *header_end(const char *buf)
{
    const char *end = strstr(buf, "\r\n\r\n");
    if (end != NULL)
        return end;
    return strstr(buf, "\n\n");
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

// close 중 errno 변경 방지, 항상 -1 반환
static int close_keep_errno(int fd)
{
    int saved = errno;
    close(fd);
    errno = saved;
    return -1;
}
