/**
 * OpenAI API 연결 판정 (libcurl + json-c)
 * 입력: 마스킹한 프로세스 정보 JSON
 * 출력: verdict, confidence, category, indicators, reason
 * llm_judge는 블로킹 호출이므로 워커 스레드에서만 사용
 */
#ifndef EGRIX_LLM_H
#define EGRIX_LLM_H

#include "detect/detector.h"
#include "detect/policy.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_LLM_TIMEOUT_SEC 20
#define EG_LLM_CONNECT_TIMEOUT_SEC 5
#define EG_LLM_MAX_RESPONSE (1024 * 1024)
#define EG_API_KEY_LEN 256

// gpt-6-luna 단가 (USD / 1M tokens)
#define EG_PRICE_INPUT 0.10
#define EG_PRICE_OUTPUT 0.50

#define EG_MAX_INDICATORS 5 // 로그에 표시할 판단 근거 최대 개수

/**
 * API 키 파일 로드와 curl 전역 초기화, 스레드 생성 전 1회 호출
 * 키 파일에 그룹/기타 사용자 권한이 있으면 경고
 * 반환값: 성공 0, 키 파일 읽기 실패 시 -1
 */
int llm_init(const char *key_path, const struct eg_policy *policy);
void llm_cleanup(void);

// 진행 중인 요청 중단 (종료 시 대기 시간 단축)
void llm_abort(void);

#define EG_LLM_ABORTED (-2) // llm_abort로 중단된 요청

/**
 * 연결 하나 판정, 결과를 out에 저장
 * 네트워크/HTTP/형식 오류 시 -1, out->reason에 오류 요약 저장
 * 종료 중 중단 시 EG_LLM_ABORTED
 */
int llm_judge(const struct eg_conn *c, const struct eg_proc_info *pi,
              struct eg_judgement *out);

/**
 * 누적 사용량 (성공한 호출 기준)
 * 예상 비용 계산용, 스레드 안전
 */
void llm_usage(long *calls, long *input_tokens, long *output_tokens);

// 판정 요청 본문 생성 (테스트 확인용), 호출자가 free
char *llm_build_body(const struct eg_conn *c, const struct eg_proc_info *pi);

#endif // EGRIX_LLM_H
