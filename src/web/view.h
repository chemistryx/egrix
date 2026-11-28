/**
 * API 응답용 JSON 변환 (연결 상태, 이벤트 기록)
 * /api/connections, /api/events, SSE 스트림이 같은 형식 사용
 * 반환한 json_object는 호출자가 json_object_put 또는 다른 객체에 추가
 * 시각은 UTC 오프셋을 포함한 ISO 8601 ("2026-11-24T21:30:00+09:00")
 */
#ifndef EGRIX_VIEW_H
#define EGRIX_VIEW_H

#include <json-c/json.h>

#include "core/conn_state.h"
#include "core/event_ring.h"

/**
 * 연결 항목: id(소켓 inode), pid, process, user, exe, cmdline, parent, cwd,
 *   local, remote, 판정 필드, first_seen
 * 판정 필드: verdict, source, confidence, category, signals, reason, reason_ko
 */
json_object *view_conn(const struct eg_conn_entry *e);

/**
 * 이벤트 기록: id, conn_id(연결 항목 id와 같은 소켓 inode), time, level, tag,
 *   pid, process, user, exe, cmdline, parent, cwd, local, remote, message
 * 판정 이벤트면 판정 필드 추가
 */
json_object *view_event(const struct eg_event_record *r);

/**
 * 판정 필드 (verdict, source, confidence, category, signals, reason,
 * reason_ko)를 obj에 추가
 */
void view_add_judgement(json_object *obj, const struct eg_judgement *j);

// ISO 8601 시각 문자열 객체 ("2026-11-24T21:30:00+09:00")
json_object *view_time(time_t t);

// 밀리초 포함 ISO 8601 시각 ("2026-11-24T21:30:00.123+09:00")
json_object *view_time_ms(time_t t, int ms);

#endif // EGRIX_VIEW_H
