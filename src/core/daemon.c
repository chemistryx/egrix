#include "core/daemon.h"
#include "core/logger.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_ready_fd = -1; // 원래 프로세스로 이어진 pipe 쓰기 쪽

static void wait_ready(int fd);
static void redirect_stdio(void);


int daemon_begin(void)
{
    int pfd[2];
    if (pipe(pfd) < 0)
        return -1;
    fcntl(pfd[1], F_SETFD, FD_CLOEXEC); // nft 등 exec한 자식에 상속 방지

    fflush(NULL); // 버퍼에 남은 출력이 자식에서 중복 출력되지 않도록 비움
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid > 0) {
        close(pfd[1]);
        wait_ready(pfd[0]); // 반환하지 않음
    }

    // 자식: 새 세션을 만들어 터미널과 분리
    close(pfd[0]);
    if (setsid() < 0)
        _exit(1);

    // 세션 리더가 아닌 손자로 한 번 더 분기해 터미널 재획득 방지
    pid = fork();
    if (pid < 0)
        _exit(1);
    if (pid > 0)
        _exit(0);

    umask(027);
    g_ready_fd = pfd[1];
    return 0;
}

void daemon_ready(void)
{
    if (g_ready_fd < 0)
        return;

    if (chdir("/") < 0)
        log_warn("daemon: chdir /: %s", strerror(errno));
    redirect_stdio();

    // 원래 프로세스가 먼저 종료되어 통지에 실패해도 데몬은 계속 실행
    char ok = 0;
    if (write(g_ready_fd, &ok, 1) != 1)
        log_warn("daemon: start notification failed");
    close(g_ready_fd);
    g_ready_fd = -1;
}


// 손자의 성공 통지(1바이트)를 받으면 exit 0, 통지 없이 pipe가 닫히면 exit 1
static void wait_ready(int fd)
{
    char ok;
    ssize_t n = read(fd, &ok, 1);
    close(fd);
    exit(n == 1 ? 0 : 1);
}

static void redirect_stdio(void)
{
    int fd = open("/dev/null", O_RDWR);
    if (fd < 0)
        return;

    dup2(fd, STDIN_FILENO);
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    if (fd > STDERR_FILENO)
        close(fd);
}
