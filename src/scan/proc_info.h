/**
 * 프로세스 정보 수집과 리버스 셸 신호 판별
 * 대상: /proc/<pid>/{status,exe,cmdline,cwd,fd}
 */
#ifndef EGRIX_PROC_INFO_H
#define EGRIX_PROC_INFO_H

#include <limits.h>
#include <sys/types.h>

#define EG_MAX_CHAIN 8
#define EG_COMM_LEN 16 // 커널 TASK_COMM_LEN
#define EG_CHAIN_NAME_LEN 32 // 부모 이름 (exe 파일명, 길면 잘림)
#define EG_USER_LEN 32
#define EG_CMDLINE_LEN 1024

struct eg_proc_info {
    pid_t pid;
    pid_t ppid;
    uid_t uid;
    char user[EG_USER_LEN];
    char comm[EG_COMM_LEN];
    char exe[PATH_MAX]; // " (deleted)" 제거 경로, 읽기 실패 시 ""
    int exe_deleted;
    char cmdline[EG_CMDLINE_LEN]; // '\0' -> ' '
    char cwd[PATH_MAX];
    char chain[EG_MAX_CHAIN][EG_CHAIN_NAME_LEN]; // [0]: 부모, PID 1 제외
    int chain_len;
    int stdio_is_socket; // fd 0, 1 모두 소켓이면 1 (유닉스 소켓 포함)
    // fd 0, 1 소켓 inode (아니면 0), 유닉스 소켓쌍 오탐 제거용
    unsigned long stdio_inode[2];
};

// 프로세스 종료 시 -1, exe/cwd 권한 부족은 빈 문자열로 성공 처리
int get_proc_info(pid_t pid, struct eg_proc_info *out);

/**
 * 화면과 로그에 표시할 프로세스 이름: exe 파일명, exe가 비어 있으면 comm
 * comm은 프로세스가 바꿀 수 있어 위장에 쓰일 수 있으므로 exe 우선
 */
const char *proc_name(const char *exe, const char *comm);

// 셸(comm 또는 exe 이름)이고 fd 0, 1이 모두 소켓이면 1, 아니면 0, 실패 시 -1
int is_shell_on_socket(pid_t pid);

/**
 * 셸이고 fd 0, 1이 모두 conn_inode 소켓이면 1, 아니면 0, 실패 시 -1
 * 유닉스 소켓쌍 stdio를 가진 셸은 0
 */
int is_reverse_shell(pid_t pid, unsigned long conn_inode);

#endif // EGRIX_PROC_INFO_H
