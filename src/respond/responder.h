/**
 * 차단 대응: 프로세스 트리 kill, nft 목적지 차단
 * nft는 전용 테이블 inet egrix만 사용, 기본 policy는 accept 유지
 * 대응기 스레드 하나에서만 호출 (내부 static 버퍼 사용)
 */
#ifndef EGRIX_RESPONDER_H
#define EGRIX_RESPONDER_H

#include "scan/tcp_table.h"

#define EG_MAX_PROCS 32768 // kill 대상 탐색 시 /proc 스냅샷 크기
#define EG_MAX_VICTIMS 256 // 한 번에 kill하는 최대 프로세스 수

/**
 * inet egrix 테이블 재생성 (set blocked4, blocked6, output 체인)
 * root 권한과 nft 필요, 실패 시 -1
 */
int responder_init(void);

// inet egrix 테이블 삭제, 실패 시 -1
int responder_cleanup(void);

/**
 * pid와 그 자손을 victims에 추가 (이미 있는 pid는 제외), 최대 max개
 * freeze면 pid를 먼저 SIGSTOP (수집 중 추가 fork 방지)
 * pid 1과 자기 자신은 제외
 * 반환값: 추가 후 victims 개수, 대상이 아니거나 실패 시 n 그대로
 */
int responder_collect_tree(pid_t pid, int freeze, pid_t *victims, int n,
                           int max);

/**
 * victims를 뒤에서부터(자손 먼저) SIGKILL, 성공 여부를 killed[i]에 기록
 * 반환값: kill한 프로세스 수
 */
int responder_kill_pids(const pid_t *victims, int n, int *killed);

/**
 * 목적지 (IP . 포트)를 timeout초 동안 차단
 * ::ffff:a.b.c.d 형태는 IPv4로 변환해 blocked4에 추가
 */
int responder_block_dst(const struct eg_conn *c, int timeout);

#endif // EGRIX_RESPONDER_H
