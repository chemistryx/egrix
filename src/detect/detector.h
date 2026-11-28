/**
 * 아웃바운드 연결 판정
 * 강한 신호(리버스 셸) -> 루프백 제외 -> 허용 목록 순으로 검사
 * 어디에도 해당하지 않으면 PENDING (LLM 판정 대상)
 */
#ifndef EGRIX_DETECTOR_H
#define EGRIX_DETECTOR_H

#include "detect/policy.h"
#include "scan/inode_map.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_MAX_HOLDERS 64 // 소켓 하나를 공유하는 최대 pid 수
#define EG_REASON_LEN 256
#define EG_REASON_KO_LEN 512 // 한국어 판정 이유 (UTF-8, 글자당 최대 3바이트)
#define EG_SOURCE_LEN 16
#define EG_CATEGORY_LEN 32
#define EG_MAX_SIGNALS 5 // 판단 근거 최대 개수
#define EG_SIGNAL_LEN 80 // 판단 근거 하나의 최대 길이

enum eg_verdict {
    EG_VERDICT_ALLOW,
    EG_VERDICT_BLOCK,
    EG_VERDICT_REVIEW, // 사람 확인 필요
    EG_VERDICT_PENDING, // LLM 판정 대기
};

/**
 * 판정 상세 (이벤트 출력, 판정 캐시 저장용)
 * 규칙 판정은 confidence 1.0, LLM 판정은 모델 응답 값
 */
struct eg_judgement {
    enum eg_verdict verdict;
    char source[EG_SOURCE_LEN]; // "rule", "LLM", "user", "LLM(cached)" 등
    double confidence;
    int downgraded; // LLM block이 임계값 미만이라 REVIEW로 강등되면 1
    char category[EG_CATEGORY_LEN]; // reverse_shell, c2, dropper 등
    char signals[EG_MAX_SIGNALS][EG_SIGNAL_LEN]; // 판단 근거 (짧은 구절)
    int signal_count;
    char reason[EG_REASON_LEN]; // 판정 이유 (영어)
    char reason_ko[EG_REASON_KO_LEN]; // 판정 이유 (한국어)
};

/**
 * 연결 소켓을 보유한 모든 pid 중 리버스 셸 탐색
 * 반환값: 리버스 셸 pid, 없으면 -1
 */
pid_t detect_reverse_shell(const struct eg_inode_map *map,
                           const struct eg_conn *c);

/**
 * 강한 신호 검사 다음 순서의 판정 (허용 목록)
 * 루프백 연결은 호출 전에 제외 (core/monitor)
 * reason, reason_ko에 영어, 한국어 판정 이유 저장 (정적 문자열)
 */
enum eg_verdict detect_policy(const struct eg_policy *p,
                              const struct eg_conn *c,
                              const struct eg_proc_info *pi,
                              const char **reason, const char **reason_ko);

// 목적지가 127.0.0.0/8, ::1, ::ffff:127.x 이면 1
int is_loopback_dst(const struct eg_conn *c);

const char *eg_verdict_str(enum eg_verdict v);

/**
 * 영어, 한국어 판정 이유 저장
 * 버퍼보다 길면 잘림, 잘린 자리의 불완전한 UTF-8 글자는 제거
 */
void judgement_set_reason(struct eg_judgement *j, const char *en,
                          const char *ko);

/**
 * 판단 근거 하나 추가
 * EG_MAX_SIGNALS개를 넘으면 무시, EG_SIGNAL_LEN보다 길면 잘림
 */
void judgement_add_signal(struct eg_judgement *j, const char *signal);

// 판단 근거를 ", "로 이어 out에 저장 (로그 출력, 단어 검색용)
void judgement_join_signals(const struct eg_judgement *j, char *out,
                            size_t size);

#endif // EGRIX_DETECTOR_H
