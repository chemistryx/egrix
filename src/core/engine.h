/**
 * 판정 엔진 스레드 (LLM 워커, 대응기)
 * 스캔 루프 -> 판정 큐 -> LLM 워커 x2 -> 판정 캐시, 이벤트
 * 스캔 루프, LLM 워커 -> 차단 큐 -> 대응기 (kill, nft)
 * 스레드 사이는 큐로만 통신
 */
#ifndef EGRIX_ENGINE_H
#define EGRIX_ENGINE_H

#include "core/config.h"
#include "detect/detector.h"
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
    pid_t held_pid; // hold all로 SIGSTOP한 pid, 보류하지 않았으면 0
};

struct eg_block_req {
    struct eg_conn conn;
    struct eg_proc_info proc;
    struct eg_judgement judgement; // 차단 판정 (침해 분석 보고서용)
};

/**
 * 큐 생성, 대응기 스레드와 LLM 워커 스레드 시작
 * use_llm이 0이면 워커 미생성
 * dry_run이면 대응기가 kill, nft 생략
 */
int engine_start(const struct eg_config *cfg, int dry_run, int use_llm);

/**
 * 큐 닫기, 진행 중인 LLM 요청 중단, 스레드 종료 대기, 보류 프로세스 재개
 * 반환값: 재개한 보류 프로세스 수
 */
int engine_stop(void);

/**
 * 판정 큐에 추가, 가득 찼으면 -1
 * hold all이면 추가 전에 프로세스 SIGSTOP (판정 후 재개, 종료 또는 REVIEW 보류)
 */
int engine_submit_judge(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const struct eg_cache_key *key);

// 차단 큐에 추가, 가득 찼으면 -1
int engine_submit_block(const struct eg_conn *c, const struct eg_proc_info *pi,
                        const struct eg_judgement *j);

/**
 * pid를 SIGSTOP 후 보류 목록에 기록 (종료 시 engine_stop이 일괄 재개)
 * 반환값: 보류한 pid, 대상 제외/이미 보류 중/실패 시 0
 */
pid_t engine_hold(pid_t pid);

// 보류 목록에서 제거, resume이면 SIGCONT로 재개, pid가 0이면 무시
void engine_release(pid_t pid, int resume);

#endif // EGRIX_ENGINE_H
