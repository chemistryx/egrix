/**
 * 판정, 대응 이벤트 출력 (4단계에서 웹 전송용 이벤트 링 버퍼로 확장)
 * BLOCK, REVIEW 판정은 여러 줄 상세 블록, 그 외는 한 줄 요약
 * 여러 스레드에서 호출, 내부 mutex로 이벤트 단위 출력 보장
 * 터미널 출력 시에만 판정별 색상 적용
 */
#ifndef EGRIX_EVENT_H
#define EGRIX_EVENT_H

#include "detect/detector.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_LOG_WIDTH 80
#define EG_LOG_CMDLINE_MAX 160 // 로그에 표시할 cmdline 최대 길이

// "[일시] [TAG] comm(pid) -> 원격 | 메시지" 한 줄
void event_brief(const char *tag, const struct eg_conn *c,
                 const struct eg_proc_info *pi, const char *msg);

// 1이면 ALLOW 판정도 상세 블록으로 출력 (기본 0)
void event_set_verbose(int verbose);

/**
 * 판정 출력
 * BLOCK, REVIEW: 요약 줄 + 상세 필드
 *   (exe, user, cmdline, 부모, cwd, 근거, 사유)
 * ALLOW: "LLM conf=0.94 type=benign_service" 형식 한 줄 (verbose면 상세 블록)
 * cmdline은 마스킹 후 출력
 */
void event_judgement(const struct eg_conn *c, const struct eg_proc_info *pi,
                     const struct eg_judgement *j);

// "[일시] [ACTION] comm(pid) -> 원격 | 메시지" 한 줄 (대응 결과)
void event_action(const struct eg_conn *c, const struct eg_proc_info *pi,
                  const char *fmt, ...) __attribute__((format(printf, 3, 4)));

#endif // EGRIX_EVENT_H
