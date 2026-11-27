#include "scan/proc_info.h"
#include "scan/procfs.h"

#include <pwd.h>
#include <stdio.h>
#include <string.h>

static void read_exe(pid_t pid, struct eg_proc_info *out);
static void read_cmdline(pid_t pid, char *out, size_t size);
static void build_chain(pid_t ppid, struct eg_proc_info *out);
static void lookup_user(uid_t uid, char *out, size_t size);
static int is_shell_name(const char *name);
static int exe_is_shell(pid_t pid);


int get_proc_info(pid_t pid, struct eg_proc_info *out)
{
    memset(out, 0, sizeof(*out));
    out->pid = pid;

    int ret = procfs_read_status(pid, out->comm, sizeof(out->comm),
                                 &out->ppid, &out->uid);
    if (ret < 0)
        return -1; // 프로세스 종료

    lookup_user(out->uid, out->user, sizeof(out->user));
    read_exe(pid, out);
    read_cmdline(pid, out->cmdline, sizeof(out->cmdline));

    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/cwd", (int)pid);
    procfs_readlink(path, out->cwd, sizeof(out->cwd));

    build_chain(out->ppid, out);

    out->stdio_is_socket = (procfs_fd_is_socket(pid, 0) == 1 &&
                            procfs_fd_is_socket(pid, 1) == 1);
    out->stdio_inode[0] = procfs_fd_socket_inode(pid, 0);
    out->stdio_inode[1] = procfs_fd_socket_inode(pid, 1);
    return 0;
}

const char *proc_name(const char *exe, const char *comm)
{
    const char *slash = strrchr(exe, '/');
    if (slash == NULL || slash[1] == '\0')
        return comm;
    return slash + 1;
}

int is_shell_on_socket(pid_t pid)
{
    char comm[EG_COMM_LEN];

    if (procfs_read_status(pid, comm, sizeof(comm), NULL, NULL) < 0)
        return -1;

    // comm 위조 대비 exe 파일명도 확인
    int is_shell = is_shell_name(comm) || exe_is_shell(pid);
    if (!is_shell)
        return 0;

    // fd가 닫혀 있어 stat 실패 시(-1)도 소켓 아님으로 판정
    if (procfs_fd_is_socket(pid, 0) == 1 && procfs_fd_is_socket(pid, 1) == 1)
        return 1;
    return 0;
}

int is_reverse_shell(pid_t pid, unsigned long conn_inode)
{
    int shell = is_shell_on_socket(pid);
    if (shell != 1)
        return shell;

    // stdio 소켓과 해당 TCP 연결의 일치 여부 확인
    if (procfs_fd_socket_inode(pid, 0) != conn_inode)
        return 0;
    if (procfs_fd_socket_inode(pid, 1) != conn_inode)
        return 0;
    return 1;
}


static void read_exe(pid_t pid, struct eg_proc_info *out)
{
    static const char suffix[] = " (deleted)";
    const size_t suffix_len = sizeof(suffix) - 1;
    char path[64];

    snprintf(path, sizeof(path), "/proc/%d/exe", (int)pid);
    ssize_t n = procfs_readlink(path, out->exe, sizeof(out->exe));

    out->exe_deleted = 0;
    if (n < (ssize_t)suffix_len)
        return;
    if (strcmp(out->exe + n - suffix_len, suffix) != 0)
        return;

    out->exe[n - suffix_len] = '\0';
    out->exe_deleted = 1;
}

static void read_cmdline(pid_t pid, char *out, size_t size)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/cmdline", (int)pid);

    ssize_t n = procfs_read_file(path, out, size);
    if (n <= 0) {
        out[0] = '\0';
        return;
    }

    for (ssize_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)out[i];
        if (ch == '\0')
            out[i] = ' '; // 인자 구분자
        else if (ch < 0x20 || ch == 0x7f)
            out[i] = '?'; // 제어문자 치환
    }

    while (n > 0 && out[n - 1] == ' ')
        out[--n] = '\0';
}

/**
 * 부모 이름 목록 (proc_name 기준), PID 1에 닿거나 EG_MAX_CHAIN개를 채우면 중단
 * 권한 부족으로 exe를 읽을 수 없는 부모는 comm 사용
 */
static void build_chain(pid_t ppid, struct eg_proc_info *out)
{
    pid_t cur = ppid;
    out->chain_len = 0;

    while (cur > 1 && out->chain_len < EG_MAX_CHAIN) {
        char comm[EG_COMM_LEN];
        char exe[PATH_MAX] = "";
        char path[64];
        pid_t next = 0;

        if (procfs_read_status(cur, comm, sizeof(comm), &next, NULL) < 0)
            break; // 부모 종료
        snprintf(path, sizeof(path), "/proc/%d/exe", (int)cur);
        procfs_readlink(path, exe, sizeof(exe));

        snprintf(out->chain[out->chain_len], EG_CHAIN_NAME_LEN, "%s",
                 proc_name(exe, comm));
        out->chain_len++;
        cur = next;
    }
}

static void lookup_user(uid_t uid, char *out, size_t size)
{
    struct passwd pw;
    struct passwd *res = NULL;
    char buf[1024];

    if (getpwuid_r(uid, &pw, buf, sizeof(buf), &res) == 0 && res != NULL)
        snprintf(out, size, "%s", res->pw_name);
    else
        snprintf(out, size, "%u", (unsigned)uid); // passwd에 없는 uid
}

static int is_shell_name(const char *name)
{
    static const char *const shells[] = {
        "sh", "bash", "dash", "zsh", "ksh", "mksh",
        "csh", "tcsh", "fish", "ash", "busybox",
    };
    const size_t n_shells = sizeof(shells) / sizeof(shells[0]);

    for (size_t i = 0; i < n_shells; i++) {
        if (strcmp(name, shells[i]) == 0)
            return 1;
    }
    return 0;
}

// exe 파일명 기준 셸 여부
static int exe_is_shell(pid_t pid)
{
    char path[64];
    char exe[PATH_MAX];

    snprintf(path, sizeof(path), "/proc/%d/exe", (int)pid);
    if (procfs_readlink(path, exe, sizeof(exe)) < 0)
        return 0;

    char *deleted = strstr(exe, " (deleted)");
    if (deleted != NULL)
        *deleted = '\0';

    const char *slash = strrchr(exe, '/');
    const char *name = (slash != NULL) ? slash + 1 : exe;
    return is_shell_name(name);
}
