#include "web/static.h"
#include "web/http.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_safe_path(const char *path);
static int is_page_path(const char *path);
static const char *content_type(const char *path);
static char *read_file(const char *file, size_t *len);


int static_send(int fd, const char *root, const char *path)
{
    if (is_page_path(path))
        path = "/index.html";
    if (!is_safe_path(path)) {
        http_send_error(fd, 404, NULL);
        return 404;
    }

    char file[PATH_MAX];
    int n = snprintf(file, sizeof(file), "%s%s", root, path);
    if (n < 0 || (size_t)n >= sizeof(file)) {
        http_send_error(fd, 404, NULL);
        return 404;
    }

    size_t len;
    char *body = read_file(file, &len);
    if (body == NULL) {
        http_send_error(fd, 404, NULL);
        return 404;
    }

    // 화면 수정이 새로고침만으로 반영되도록 캐시 사용 안 함
    http_send_headers(fd, 200, content_type(path),
                      "Cache-Control: no-cache\r\n", body, len);
    free(body);
    return 200;
}


/**
 * "/"로 시작하고 영문, 숫자, '-', '_', '.', '/'만 포함하며
 * 경로 구성 요소가 점으로 시작하지 않으면 1 ("..", 숨김 파일 차단)
 */
static int is_safe_path(const char *path)
{
    if (path[0] != '/')
        return 0;

    for (const char *p = path; *p != '\0'; p++) {
        int ok = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                 (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' ||
                 *p == '.' || *p == '/';
        if (!ok)
            return 0;
        if (*p == '/' && p[1] == '.')
            return 0;
    }
    return 1;
}

// 확장자 없는 경로면 화면 주소 (index.html 전송 대상)
static int is_page_path(const char *path)
{
    const char *name = strrchr(path, '/');
    return name != NULL && strchr(name, '.') == NULL;
}

static const char *content_type(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (dot == NULL)
        return "application/octet-stream";
    if (strcmp(dot, ".html") == 0)
        return "text/html; charset=utf-8";
    if (strcmp(dot, ".js") == 0)
        return "text/javascript; charset=utf-8";
    if (strcmp(dot, ".css") == 0)
        return "text/css; charset=utf-8";
    if (strcmp(dot, ".svg") == 0)
        return "image/svg+xml";
    if (strcmp(dot, ".png") == 0)
        return "image/png";
    if (strcmp(dot, ".ico") == 0)
        return "image/x-icon";
    if (strcmp(dot, ".woff2") == 0)
        return "font/woff2";
    return "application/octet-stream";
}

// 일반 파일 전체를 읽어 malloc한 버퍼로 반환 (호출자가 free), 실패 시 NULL
static char *read_file(const char *file, size_t *len)
{
    int fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;

    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) ||
        st.st_size > EG_STATIC_MAX_SIZE) {
        close(fd);
        return NULL;
    }

    size_t size = (size_t)st.st_size;
    char *buf = malloc(size + 1); // 빈 파일도 NULL이 아닌 버퍼 반환
    size_t done = 0;
    while (buf != NULL && done < size) {
        ssize_t r = read(fd, buf + done, size - done);
        if (r <= 0) {
            free(buf);
            buf = NULL;
            break;
        }
        done += (size_t)r;
    }
    close(fd);

    *len = done;
    return buf;
}
