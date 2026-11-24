#include "web/http.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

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

int http_send(int fd, const char *status_line, const char *content_type,
              const char *body, size_t body_len)
{
    char head[256];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %zu\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     status_line, content_type, body_len);
    if (n < 0 || (size_t)n >= sizeof(head))
        return -1;

    if (send_all(fd, head, (size_t)n) < 0)
        return -1;
    return send_all(fd, body, body_len);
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
