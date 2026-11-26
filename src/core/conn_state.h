/**
 * 현재 아웃바운드 연결과 판정 상태 테이블
 * 스캔 스레드가 기록하고 웹 스레드가 조회 (pthread rwlock)
 * 스캔마다 공개되지 않은 버퍼에 잠금 없이 새 목록을 작성한 뒤
 * 쓰기 잠금 안에서 공개 버퍼와 교체 (이중 버퍼)
 */
#ifndef EGRIX_CONN_STATE_H
#define EGRIX_CONN_STATE_H

#include <time.h>

#include "core/proc_brief.h"
#include "detect/detector.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_CONN_STATE_MAX 1024
#define EG_CONN_EXE_LEN 512

struct eg_conn_entry {
    struct eg_conn conn;
    pid_t pid;
    char comm[EG_COMM_LEN];
    char user[EG_USER_LEN];
    char exe[EG_CONN_EXE_LEN];
    struct eg_proc_brief proc; // cmdline, 부모 체인, cwd
    struct eg_judgement judgement; // verdict PENDING이면 LLM 판정 대기
    time_t first_seen;
};

// 새 목록 작성 시작 (스캔 스레드 전용)
void conn_state_begin(void);

/**
 * 작성 중인 목록에 추가 (스캔 스레드 전용)
 * 가득 차면 추가하지 않고 개수만 기록, commit 시 경고 (넘치기 시작할 때 1회)
 */
void conn_state_add(const struct eg_conn_entry *e);

/**
 * 직전에 공개한 목록에서 inode 조회 (스캔 스레드 전용)
 * 공개 목록 교체도 스캔 스레드만 하므로 잠금 없이 조회
 * 반환값: 항목, 없으면 NULL
 */
const struct eg_conn_entry *conn_state_prev(unsigned long inode);

/**
 * 작성한 목록을 inode 순으로 정렬 후 공개 (쓰기 잠금 안에서 버퍼 교체)
 * 공개 전 core/stats에 연결 수와 PENDING 수 기록, 공개 후 웹 스레드에 갱신 알림
 */
void conn_state_commit(void);

/**
 * 공개 목록 조회 (웹 스레드)
 * conn_state_rdlock과 conn_state_unlock 사이에서만 list 사용
 */
void conn_state_rdlock(void);
const struct eg_conn_entry *conn_state_list(int *count);
void conn_state_unlock(void);

// 연결, 프로세스, 판정으로 항목 채움
void conn_entry_fill(struct eg_conn_entry *e, const struct eg_conn *c,
                     const struct eg_proc_info *pi,
                     const struct eg_judgement *j, time_t first_seen);

#endif // EGRIX_CONN_STATE_H
