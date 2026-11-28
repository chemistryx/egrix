/**
 * 침해 분석 보고서의 LLM 분석 (사건 요약, 공격 유형, 영향, 확인할 조치)
 * 화면 언어 전환을 위해 문장은 영어(_en)와 한국어(_ko)를 함께 요청
 * 블로킹 호출이므로 분석 스레드에서만 사용
 */
#ifndef EGRIX_ANALYZE_H
#define EGRIX_ANALYZE_H

#include <json-c/json.h>
#include <stddef.h>

/**
 * 보고서 JSON(cmdline 마스킹 완료)으로 분석 요청
 * 성공 시 out에 분석 결과 객체 저장 (호출자가 json_object_put)
 *   severity(low|medium|high|critical), mitre(기법 id 배열),
 *   attack_type_en/_ko, summary_en/_ko, impact_en/_ko, actions_en/_ko(배열)
 * 반환값: 성공 0, 실패 -1 (error에 요약), 종료 중 중단 EG_LLM_ABORTED
 */
int llm_analyze(json_object *incident, json_object **out, char *error,
                size_t error_size);

#endif // EGRIX_ANALYZE_H
