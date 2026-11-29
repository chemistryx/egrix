/**
 * 판정, 대응 이벤트 출력
 * BLOCK, REVIEW 판정은 여러 줄 상세 블록, 그 외는 한 줄 요약
 * 로그 레벨 기준은 core/logger.h, 설정 레벨 미만은 출력 생략
 * INFO 이상 이벤트는 출력 레벨과 관계없이 core/event_ring에도 기록
 * 여러 스레드에서 호출, core/logger의 출력 잠금으로 이벤트 단위 출력 보장
 */
#ifndef EGRIX_EVENT_H
#define EGRIX_EVENT_H

#include "core/logger.h"
#include "detect/detector.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_LOG_WIDTH 80
#define EG_LOG_CMDLINE_MAX 160 // 로그에 표시할 cmdline 최대 길이

/**
 * "[일시][레벨][TAG] comm(pid) -> 원격 | 메시지" 한 줄, 설정 레벨 미만은 생략
 * msg_ko는 대시보드용 한국어 메시지 (화면, 로그에는 msg만 출력), 없으면 NULL
 */
void event_brief(enum eg_log_level level, const char *tag,
                 const struct eg_conn *c, const struct eg_proc_info *pi,
                 const char *msg, const char *msg_ko);

/**
 * 판정 출력
 * BLOCK, REVIEW (WARN): 요약 줄 + 상세 필드
 *   (exe, user, cmdline, 부모, cwd, 근거, 사유)
 * 새 LLM 판정 ALLOW (INFO): "LLM conf=0.94 type=benign_service" 형식 한 줄
 * 사용자, 시간 초과 결정 ALLOW (INFO): "user type=benign_service" 형식 한 줄
 * 캐시 ALLOW (DEBUG): 한 줄, DEBUG 레벨에서는 모든 ALLOW를 상세 블록으로 출력
 * cmdline은 마스킹 후 출력
 */
void event_judgement(const struct eg_conn *c, const struct eg_proc_info *pi,
                     const struct eg_judgement *j);

// "[일시][WARN][ACTION] comm(pid) -> 원격 | 메시지" 한 줄 (대응 결과, WARN)
void event_action(const struct eg_conn *c, const struct eg_proc_info *pi,
                  const char *msg, const char *msg_ko);

/**
 * 이벤트 기록 없이 화면, 로그에만 출력 (침해 분석 보고서 등 보조 줄)
 * "[일시][레벨][TAG] 이름(pid) -> 원격 | 메시지" 형식은 다른 이벤트와 같음
 */
void event_note(enum eg_log_level level, const char *tag, const char *process,
                int pid, const char *remote, const char *fmt, ...)
    __attribute__((format(printf, 6, 7)));

#endif // EGRIX_EVENT_H
