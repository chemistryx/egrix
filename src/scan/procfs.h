/**
 * /proc 읽기 공통 보조 함수 (스캐너 내부용)
 * 경로 실패(ENOENT, EACCES)는 -1 또는 0으로 반환, 호출자가 해당 항목 건너뜀
 */
#ifndef EGRIX_PROCFS_H
#define EGRIX_PROCFS_H

#include <sys/types.h>

// 작은 파일 전체 읽기 후 '\0' 종료, 읽은 길이 또는 -1
ssize_t procfs_read_file(const char *path, char *buf, size_t size);

// readlink 결과의 '\0' 종료 처리, 길이 또는 -1
ssize_t procfs_readlink(const char *path, char *buf, size_t size);

// 이름이 숫자로만 구성되면 1 (PID 디렉터리, fd 번호 판별용)
int procfs_is_number(const char *s);

/**
 * /proc/<pid>/status에서 Name, PPid, Uid(real) 추출
 * 불필요한 항목은 NULL 전달
 */
int procfs_read_status(pid_t pid, char *comm, size_t comm_len,
                       pid_t *ppid, uid_t *uid);

// 소켓이면 1, 아니면 0, stat 실패 시 -1
int procfs_fd_is_socket(pid_t pid, int fd);

// "socket:[inode]" 링크의 inode, 소켓이 아니면 0
unsigned long procfs_fd_socket_inode(pid_t pid, int fd);

#endif // EGRIX_PROCFS_H
