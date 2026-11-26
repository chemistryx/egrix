/**
 * 파싱한 이벤트 필터와 이벤트 기록 비교
 * 값이 없는 필드(판정 없는 이벤트의 conf)는 어떤 비교와도 불일치
 */
#ifndef EGRIX_EVENT_MATCH_H
#define EGRIX_EVENT_MATCH_H

#include "core/event_filter.h"
#include "core/event_ring.h"

// 이벤트가 필터와 일치하면 1, 빈 필터는 모든 이벤트와 일치
int event_match(const struct eg_event_filter *f,
                const struct eg_event_record *r);

#endif // EGRIX_EVENT_MATCH_H
