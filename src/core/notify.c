#include "core/notify.h"

#include <fcntl.h>
#include <unistd.h>

static int g_pipe[2] = { -1, -1 }; // [0] 읽기 (웹 스레드 poll), [1] 쓰기

static void set_nonblock_cloexec(int fd);


int notify_init(void)
{
    if (pipe(g_pipe) < 0)
        return -1;

    set_nonblock_cloexec(g_pipe[0]);
    set_nonblock_cloexec(g_pipe[1]);
    return 0;
}

void notify_close(void)
{
    for (int i = 0; i < 2; i++) {
        if (g_pipe[i] >= 0)
            close(g_pipe[i]);
        g_pipe[i] = -1;
    }
}

void notify_send(int kind)
{
    if (g_pipe[1] < 0)
        return;

    char byte = (char)kind;
    ssize_t n = write(g_pipe[1], &byte, 1);
    (void)n; // EAGAIN: 읽지 않은 알림이 가득 찬 상태
}

int notify_fd(void)
{
    return g_pipe[0];
}

int notify_drain(void)
{
    char buf[256];
    int kinds = 0;
    ssize_t n;

    // 논블로킹이므로 비면 EAGAIN으로 종료
    while ((n = read(g_pipe[0], buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < n; i++)
            kinds |= buf[i];
    }
    return kinds;
}


// exec된 자식(nft)으로 상속 방지, 쓰기와 읽기 모두 대기 없이 반환
static void set_nonblock_cloexec(int fd)
{
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
}
