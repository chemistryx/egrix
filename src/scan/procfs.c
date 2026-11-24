// /proc 읽기 공통 보조 함수
#include "scan/procfs.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

ssize_t procfs_read_file(const char *path, char *buf, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;

    size_t total = 0;
    while (total < size - 1) {
        ssize_t n = read(fd, buf + total, size - 1 - total);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            close(fd);
            return -1;
        }
        if (n == 0)
            break;
        total += (size_t)n;
    }

    close(fd);
    buf[total] = '\0';
    return (ssize_t)total;
}

ssize_t procfs_readlink(const char *path, char *buf, size_t size)
{
    ssize_t n = readlink(path, buf, size - 1);
    if (n < 0) {
        buf[0] = '\0';
        return -1;
    }
    buf[n] = '\0';
    return n;
}

int procfs_is_number(const char *s)
{
    if (*s == '\0')
        return 0;

    for (; *s != '\0'; s++) {
        if (!isdigit((unsigned char)*s))
            return 0;
    }
    return 1;
}

int procfs_read_status(pid_t pid, char *comm, size_t comm_len,
                       pid_t *ppid, uid_t *uid)
{
    char path[64];
    char buf[4096];

    snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
    if (procfs_read_file(path, buf, sizeof(buf)) < 0)
        return -1;

    char *save = NULL;
    char *line = strtok_r(buf, "\n", &save);

    while (line != NULL) {
        if (comm != NULL && strncmp(line, "Name:", 5) == 0) {
            const char *value = line + 5;
            while (*value == ' ' || *value == '\t')
                value++;
            snprintf(comm, comm_len, "%s", value);
        } else if (ppid != NULL && strncmp(line, "PPid:", 5) == 0) {
            *ppid = (pid_t)strtol(line + 5, NULL, 10);
        } else if (uid != NULL && strncmp(line, "Uid:", 4) == 0) {
            *uid = (uid_t)strtoul(line + 4, NULL, 10); // 첫 값: real uid
        }
        line = strtok_r(NULL, "\n", &save);
    }
    return 0;
}

int procfs_fd_is_socket(pid_t pid, int fd)
{
    char path[64];
    struct stat st;

    snprintf(path, sizeof(path), "/proc/%d/fd/%d", (int)pid, fd);
    if (stat(path, &st) < 0)
        return -1;
    return S_ISSOCK(st.st_mode) ? 1 : 0;
}

unsigned long procfs_fd_socket_inode(pid_t pid, int fd)
{
    char path[64];
    char target[64];
    unsigned long inode;

    snprintf(path, sizeof(path), "/proc/%d/fd/%d", (int)pid, fd);
    if (procfs_readlink(path, target, sizeof(target)) < 0)
        return 0;
    if (sscanf(target, "socket:[%lu]", &inode) != 1)
        return 0;
    return inode;
}
