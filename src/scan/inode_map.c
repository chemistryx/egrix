// 소켓 inode -> PID 맵
#include "scan/inode_map.h"
#include "scan/procfs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>

static void scan_pid_fds(pid_t pid, struct eg_inode_map *out);
static int cmp_inode_entry(const void *a, const void *b);
static int lower_bound(const struct eg_inode_map *map, unsigned long inode);


int build_inode_map(struct eg_inode_map *out)
{
    out->n = 0;
    out->truncated = 0;

    DIR *proc = opendir("/proc");
    if (proc == NULL)
        return -1;

    struct dirent *de;
    while ((de = readdir(proc)) != NULL) {
        if (!procfs_is_number(de->d_name)) // 이름이 숫자인 항목만 PID
            continue;
        scan_pid_fds((pid_t)strtol(de->d_name, NULL, 10), out);
    }
    closedir(proc);

    qsort(out->entries, (size_t)out->n, sizeof(out->entries[0]),
          cmp_inode_entry);
    return 0;
}

pid_t inode_map_find(const struct eg_inode_map *map, unsigned long inode)
{
    int i = lower_bound(map, inode);

    if (i < map->n && map->entries[i].inode == inode)
        return map->entries[i].pid;
    return -1;
}

int inode_map_find_all(const struct eg_inode_map *map, unsigned long inode,
                       pid_t *pids, int max)
{
    int count = 0;

    for (int i = lower_bound(map, inode); i < map->n; i++) {
        if (map->entries[i].inode != inode || count >= max)
            break;
        pids[count++] = map->entries[i].pid;
    }
    return count;
}


// pid의 소켓 fd를 out에 추가
static void scan_pid_fds(pid_t pid, struct eg_inode_map *out)
{
    char dirpath[64];
    snprintf(dirpath, sizeof(dirpath), "/proc/%d/fd", (int)pid);

    DIR *d = opendir(dirpath);
    if (d == NULL)
        return; // ENOENT, EACCES 시 건너뜀

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!procfs_is_number(de->d_name))
            continue;

        unsigned long inode = procfs_fd_socket_inode(pid, atoi(de->d_name));
        if (inode == 0)
            continue;

        if (out->n >= EG_MAX_INODES) {
            out->truncated = 1;
            break;
        }
        out->entries[out->n].inode = inode;
        out->entries[out->n].pid = pid;
        out->n++;
    }
    closedir(d);
}

static int cmp_inode_entry(const void *a, const void *b)
{
    const struct eg_inode_entry *x = a;
    const struct eg_inode_entry *y = b;

    if (x->inode < y->inode)
        return -1;
    if (x->inode > y->inode)
        return 1;
    if (x->pid < y->pid)
        return -1;
    if (x->pid > y->pid)
        return 1;
    return 0;
}

// inode 이상인 첫 위치, 같은 inode 중 최소 pid 위치
static int lower_bound(const struct eg_inode_map *map, unsigned long inode)
{
    int lo = 0;
    int hi = map->n;

    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (map->entries[mid].inode < inode)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
