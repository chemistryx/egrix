/**
 * 정책 파일 (허용 목록, 차단 유지 시간)
 * 형식: "allow <exe 실제 경로> <목적지 포트|*>", "block_timeout <초>"
 * '#' 이후는 주석
 */
#ifndef EGRIX_POLICY_H
#define EGRIX_POLICY_H

#include <stdint.h>

#define EG_MAX_RULES 256
#define EG_RULE_EXE_LEN 512
#define EG_DEFAULT_BLOCK_TIMEOUT 3600

struct eg_allow_rule {
    char exe[EG_RULE_EXE_LEN];
    uint16_t port; // 0이면 모든 포트
};

struct eg_policy {
    struct eg_allow_rule rules[EG_MAX_RULES];
    int n_rules;
    int block_timeout; // nft 차단 유지 시간 (초)
};

/**
 * 정책 파일 로드, 잘못된 줄은 경고 후 건너뜀
 * 파일 열기 실패 시 -1
 */
int policy_load(const char *path, struct eg_policy *out);

// exe와 목적지 포트가 허용 규칙에 맞으면 1
int policy_allows(const struct eg_policy *p, const char *exe, uint16_t port);

#endif // EGRIX_POLICY_H
