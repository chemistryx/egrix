/**
 * 연결 감시 루프 (메인 스레드)
 * /proc 스캔 후 아웃바운드 연결마다 판정하고 이벤트 출력, 차단과 LLM 판정 요청
 */
#ifndef EGRIX_MONITOR_H
#define EGRIX_MONITOR_H

#include "core/config.h"
#include "detect/policy.h"

#define EG_SCAN_INTERVAL_MS 500

// 설정과 정책 연결, 첫 monitor_scan 전 1회 호출
void monitor_init(const struct eg_config *cfg, const struct eg_policy *policy,
                  int use_llm);

// 스캔 1회와 새 연결 판정, EG_SCAN_INTERVAL_MS마다 호출
void monitor_scan(void);

#endif // EGRIX_MONITOR_H
