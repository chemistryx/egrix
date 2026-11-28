/**
 * OpenAI API 연결 판정 (libcurl + json-c)
 * 입력: 마스킹한 프로세스 정보 JSON
 * 출력: verdict, confidence, category, indicators, reason(영어), reason_ko
 * llm_judge는 블로킹 호출이므로 워커 스레드에서만 사용
 */
#ifndef EGRIX_LLM_H
#define EGRIX_LLM_H

#include <json-c/json.h>
#include <stddef.h>

#include "detect/detector.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_LLM_TIMEOUT_SEC 20
#define EG_LLM_CONNECT_TIMEOUT_SEC 5
#define EG_LLM_MAX_RESPONSE (1024 * 1024)
#define EG_API_KEY_LEN 256
#define EG_LLM_MODEL "gpt-6-luna"

/**
 * API 키 파일 로드와 curl 전역 초기화, 스레드 생성 전 1회 호출
 * 키 파일에 그룹/기타 사용자 권한이 있으면 경고
 * 반환값: 성공 0, 키 파일 읽기 실패 시 -1
 */
int llm_init(const char *key_path);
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
 * 지침과 입력 JSON으로 요청, 모델 출력(schema 형식 JSON 문자열)을 text에 저장
 * schema는 이 함수가 소유 (호출 후 해제됨), text는 호출자가 free
 * 반환값: 성공 0, 실패 -1 (error에 요약), 종료 중 중단 EG_LLM_ABORTED
 */
int llm_request(const char *instructions, json_object *input,
                const char *schema_name, json_object *schema, char **text,
                char *error, size_t error_size);

// 출력 스키마 조각: {"type": "string"}, {"type": "string", "enum": [...]}
json_object *llm_string_schema(void);
json_object *llm_enum_schema(const char *const *values, size_t n);


#endif // EGRIX_LLM_H
