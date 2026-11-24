#include "core/pidfile.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_fd = -1;
static char g_path[PATH_MAX];

static int try_lock(int fd);
static pid_t lock_holder(int fd);
static int write_pid(int fd);
static void close_keep_errno(int fd);


int pidfile_lock(const char *path, pid_t *holder)
{
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;

    if (try_lock(fd) < 0) {
        int busy = (errno == EACCES || errno == EAGAIN);
        if (busy)
            *holder = lock_holder(fd);
        close_keep_errno(fd);
        return busy ? 1 : -1;
    }

    if (write_pid(fd) < 0) {
        close_keep_errno(fd);
        return -1;
    }

    g_fd = fd;
    snprintf(g_path, sizeof(g_path), "%s", path);
    return 0;
}

void pidfile_unlock(void)
{
    if (g_fd < 0)
        return;

    // 잠금을 보유한 상태에서 삭제해야 다른 인스턴스의 새 파일을 지우지 않음
    unlink(g_path);
    close(g_fd);
    g_fd = -1;
}


// 파일 전체에 쓰기 잠금, 대기 없이 실패하면 -1
static int try_lock(int fd)
{
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET; // l_start 0, l_len 0: 파일 전체
    return fcntl(fd, F_SETLK, &fl);
}

// 잠금을 보유한 프로세스의 PID, 알 수 없으면 0
static pid_t lock_holder(int fd)
{
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(fd, F_GETLK, &fl) < 0 || fl.l_type == F_UNLCK)
        return 0;
    return fl.l_pid;
}

// 이전 내용을 지우고 "PID\n" 기록
static int write_pid(int fd)
{
    char buf[32];
    int n = snprintf(buf, sizeof(buf), "%d\n", (int)getpid());

    if (ftruncate(fd, 0) < 0)
        return -1;
    if (write(fd, buf, (size_t)n) != n)
        return -1;
    return 0;
}

static void close_keep_errno(int fd)
{
    int saved = errno;
    close(fd);
    errno = saved;
}
