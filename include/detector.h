/**
 * 아웃바운드 연결 판정
 * 강한 신호(리버스 셸) -> 루프백 -> 허용 목록 순으로 검사
 * 어디에도 해당하지 않으면 PENDING (3단계에서 LLM 판정)
 */
#ifndef EGRIX_DETECTOR_H
#define EGRIX_DETECTOR_H

#include "inode_map.h"
#include "policy.h"
#include "proc_info.h"
#include "tcp_table.h"

#define EG_MAX_HOLDERS 64 // 소켓 하나를 공유하는 최대 pid 수

enum eg_verdict {
    EG_VERDICT_ALLOW,
    EG_VERDICT_BLOCK,
    EG_VERDICT_PENDING, // LLM 판정 대기
};

/**
 * 연결 소켓을 보유한 모든 pid 중 리버스 셸 탐색
 * 반환값: 리버스 셸 pid, 없으면 -1
 */
pid_t detect_reverse_shell(const struct eg_inode_map *map,
                           const struct eg_conn *c);

/**
 * 강한 신호 이후 단계 판정 (루프백, 허용 목록)
 * reason에 판정 이유 저장 (정적 문자열)
 */
enum eg_verdict detect_policy(const struct eg_policy *p,
                              const struct eg_conn *c,
                              const struct eg_proc_info *pi,
                              const char **reason);

// 목적지가 127.0.0.0/8, ::1, ::ffff:127.x 이면 1
int is_loopback_dst(const struct eg_conn *c);

const char *eg_verdict_str(enum eg_verdict v);

#endif // EGRIX_DETECTOR_H
