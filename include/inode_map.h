/**
 * 소켓 inode -> PID 맵
 * eg_inode_map은 크기 문제로 static 또는 malloc 할당 필요
 */
#ifndef EGRIX_INODE_MAP_H
#define EGRIX_INODE_MAP_H

#include <sys/types.h>

#define EG_MAX_INODES 16384

struct eg_inode_entry {
    unsigned long inode;
    pid_t pid;
};

// (inode, pid) 오름차순 정렬 상태
struct eg_inode_map {
    struct eg_inode_entry entries[EG_MAX_INODES];
    int n;
    int truncated;
};

/**
 * /proc/<pid>/fd 전체 순회로 소켓 inode -> pid 맵 생성, 스캔당 1회 호출
 * 반환값: 성공 0, /proc 열기 실패 시 -1
 */
int build_inode_map(struct eg_inode_map *out);

// inode를 가진 최소 pid, 없으면 -1
pid_t inode_map_find(const struct eg_inode_map *map, unsigned long inode);

/**
 * inode를 가진 모든 pid를 pids에 최대 max개 저장
 * 반환값: 저장한 개수
 */
int inode_map_find_all(const struct eg_inode_map *map, unsigned long inode,
                       pid_t *pids, int max);

#endif // EGRIX_INODE_MAP_H
