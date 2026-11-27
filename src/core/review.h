/**
 * REVIEW 판정 연결의 사용자 결정 (대시보드의 Allow, Block)
 * 결정은 판정 캐시에 저장, 같은 실행 파일과 목적지의 이후 연결에도 적용
 * 열린 연결의 표시 판정은 다음 스캔에서 갱신 (core/monitor)
 * hold 설정이 no가 아니면 결정이나 review_timeout까지 프로세스를 멈춰 두고,
 *   시간이 지나면 review_default 판정 적용
 */
#ifndef EGRIX_REVIEW_H
#define EGRIX_REVIEW_H

#include <sys/types.h>
#include <time.h>

#include "core/config.h"
#include "detect/verdict_cache.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_REVIEW_MAX_HELD 64

enum eg_review_result {
    EG_REVIEW_OK,
    EG_REVIEW_NOT_FOUND, // 이미 닫힌 연결
    EG_REVIEW_NOT_AWAITING, // REVIEW 판정이 아니거나 이미 결정한 연결
    EG_REVIEW_QUEUE_FULL,
};

/**
 * 설정 기록, 스레드 시작 전 1회 호출
 * 로그인이 없으면(auth 0) 결정할 수 없으므로 보류하지 않음
 */
void review_init(const struct eg_config *cfg, int dry_run, int auth);

/**
 * inode 연결의 REVIEW 판정을 allow(1)면 ALLOW, 0이면 BLOCK으로 결정
 * BLOCK은 차단 큐에 추가, 같은 키로 보류 중인 프로세스도 함께 처리
 * who는 이벤트 사유에 남길 사용자 이름, 웹 스레드에서 호출
 */
enum eg_review_result review_decide(unsigned long inode, int allow,
                                    const char *who);

/**
 * REVIEW 판정을 받은 연결의 프로세스를 결정까지 보류
 * held_pid는 판정 대기 중 이미 멈춰 둔 pid (없으면 0), 보류하지 않으면 재개
 */
void review_hold(const struct eg_conn *c, const struct eg_proc_info *pi,
                 const struct eg_cache_key *key, pid_t held_pid);

// review_timeout이 지난 보류에 review_default 판정 적용, 스캔마다 호출
void review_expire(time_t now);

#endif // EGRIX_REVIEW_H
