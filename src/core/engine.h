/**
 * 판정 엔진 스레드 (LLM 워커, 대응기)
 * 스캔 루프 -> 판정 큐 -> LLM 워커 x2 -> 판정 캐시, 이벤트
 * 스캔 루프, LLM 워커 -> 차단 큐 -> 대응기 (kill, nft)
 * 스레드 사이는 큐로만 통신 (P1 권한 분리 시 큐를 IPC로 교체)
 */
#ifndef EGRIX_ENGINE_H
#define EGRIX_ENGINE_H

#include "detect/detector.h"
#include "detect/policy.h"
#include "detect/verdict_cache.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_LLM_WORKERS 2
#define EG_JUDGE_QUEUE_SIZE 64
#define EG_BLOCK_QUEUE_SIZE 64

struct eg_judge_req {
    struct eg_conn conn;
    struct eg_proc_info proc;
    struct eg_cache_key key; // 판정 완료 시 캐시 갱신용
    pid_t held_pid; // hold_pending으로 SIGSTOP한 pid, 보류하지 않았으면 0
};

struct eg_block_req {
    struct eg_conn conn;
    struct eg_proc_info proc;
    char reason[EG_REASON_LEN];
};

/**
 * 큐 생성, 대응기 스레드와 LLM 워커 스레드 시작
 * use_llm이 0이면 워커 미생성
 * dry_run이면 대응기가 kill, nft 생략
 */
int engine_start(const struct eg_policy *policy, int dry_run, int use_llm);

// 큐 닫기, 진행 중인 LLM 요청 중단, 스레드 종료 대기, 보류 프로세스 재개
void engine_stop(void);

/**
 * 판정 큐에 추가, 가득 찼으면 -1
 * hold_pending이면 추가 전에 프로세스 SIGSTOP (판정 후 재개 또는 종료)
 */
int engine_submit_judge(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const struct eg_cache_key *key);

// 차단 큐에 추가, 가득 찼으면 -1
int engine_submit_block(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const char *reason);

#endif // EGRIX_ENGINE_H
