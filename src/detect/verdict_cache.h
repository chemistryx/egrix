/**
 * LLM 판정 캐시 (키: 실행 경로 + 목적지 IP + 포트)
 * 같은 키는 LLM 재호출 없이 저장된 판정 재사용
 * 스레드 안전 (내부 rwlock), 프로세스 전체에서 하나만 사용
 */
#ifndef EGRIX_VERDICT_CACHE_H
#define EGRIX_VERDICT_CACHE_H

#include <time.h>

#include "detect/detector.h"
#include "scan/tcp_table.h"

#define EG_CACHE_SIZE 1024
#define EG_CACHE_EXE_LEN 512

struct eg_cache_key {
    char exe[EG_CACHE_EXE_LEN];
    int family;
    union eg_addr dst;
    uint16_t port;
};

/**
 * judgement.verdict가 EG_VERDICT_PENDING이면 LLM 판정 진행 중
 * 같은 키의 판정 요청 중복 방지용
 */
struct eg_cache_entry {
    struct eg_cache_key key;
    int used;
    struct eg_judgement judgement;
    time_t updated;
};

// 연결과 실행 경로로 키 생성 (memcmp 비교를 위해 전체 0 초기화)
void cache_key_make(struct eg_cache_key *key, const struct eg_conn *c,
                    const char *exe);

// 찾으면 판정을 out에 복사 후 0, 없으면 -1
int verdict_cache_lookup(const struct eg_cache_key *key,
                         struct eg_judgement *out);

/**
 * 키가 없을 때만 PENDING 항목 추가 (조회와 추가를 한 번의 잠금으로 처리)
 * 반환값: 추가 1, 이미 있음 0
 */
int verdict_cache_reserve(const struct eg_cache_key *key);

// 판정 결과 저장, 가득 차면 가장 오래된 항목 교체
void verdict_cache_store(const struct eg_cache_key *key,
                         const struct eg_judgement *j);

// LLM 실패 시 PENDING 항목 제거
void verdict_cache_remove(const struct eg_cache_key *key);

#endif // EGRIX_VERDICT_CACHE_H
