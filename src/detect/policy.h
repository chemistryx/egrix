/**
 * 정책 파일 (허용 목록, 차단 유지 시간, LLM 설정)
 * 형식: "allow <exe 실제 경로> <목적지 포트|*>", "block_timeout <초>",
 * "llm_model <이름>", "llm_api responses|chat", "llm_threshold <0~1>",
 * "hold_pending yes|no", "web_addr <IPv4>", "web_port <포트>"
 * '#' 이후는 주석
 */
#ifndef EGRIX_POLICY_H
#define EGRIX_POLICY_H

#include <stdint.h>

#define EG_MAX_RULES 256
#define EG_RULE_EXE_LEN 512
#define EG_DEFAULT_BLOCK_TIMEOUT 3600
#define EG_DEFAULT_LLM_MODEL "gpt-6-luna"
#define EG_DEFAULT_LLM_THRESHOLD 0.8
#define EG_MODEL_LEN 64
#define EG_DEFAULT_WEB_ADDR "127.0.0.1"
#define EG_DEFAULT_WEB_PORT 7749
#define EG_ADDR_LEN 16 // IPv4 문자열 최대 길이 + 1

// OpenAI 엔드포인트 종류
enum eg_llm_api {
    EG_LLM_API_RESPONSES, // /v1/responses
    EG_LLM_API_CHAT, // /v1/chat/completions
};

struct eg_allow_rule {
    char exe[EG_RULE_EXE_LEN];
    uint16_t port; // 0이면 모든 포트
};

struct eg_policy {
    struct eg_allow_rule rules[EG_MAX_RULES];
    int n_rules;
    int block_timeout; // nft 차단 유지 시간 (초)
    char llm_model[EG_MODEL_LEN];
    enum eg_llm_api llm_api;
    double llm_threshold; // LLM block 실행 최소 confidence
    int hold_pending; // LLM 판정 동안 프로세스 SIGSTOP 보류 (기본 0)
    char web_addr[EG_ADDR_LEN]; // 대시보드 수신 주소, 루프백 외에는 외부 노출
    int web_port; // 대시보드 시작 포트, 사용 중이면 다음 포트 시도
};

/**
 * 정책 파일 로드, 잘못된 줄은 경고 후 건너뜀
 * 파일 열기 실패 시 -1
 */
int policy_load(const char *path, struct eg_policy *out);

// exe와 목적지 포트가 허용 규칙에 맞으면 1
int policy_allows(const struct eg_policy *p, const char *exe, uint16_t port);

#endif // EGRIX_POLICY_H
