/**
 * 최근 60분의 분 단위 통계 (대시보드 수치 카드, Activity 차트)
 * 이벤트 기록 시 판정 종류별 개수를 더하고,
 * 연결 목록 공개 시 그 분의 열린 연결 수와 PENDING 수의 최댓값을 기록
 * 기록은 스캔, LLM 워커, 대응기 스레드, 조회는 웹 스레드 (mutex)
 */
#ifndef EGRIX_STATS_H
#define EGRIX_STATS_H

#include <time.h>

#define EG_STATS_MINUTES 60

struct eg_stats_minute {
    time_t start; // 분 시작 시각
    unsigned allow;
    unsigned review;
    unsigned block;
    int conns; // 그 분에 공개한 연결 수의 최댓값, 기록이 없으면 -1
    int pending; // 그 분에 공개한 PENDING 수의 최댓값, 기록이 없으면 -1
};

// 이벤트 종류(tag)를 현재 분에 더함, ALLOW, REVIEW, BLOCK 외에는 무시
void stats_count_event(const char *tag);

// 현재 분의 열린 연결 수와 PENDING 수 기록 (그 분의 최댓값 유지)
void stats_record_conns(int conns, int pending);

/**
 * 오래된 분부터 최근 EG_STATS_MINUTES분을 out에 복사 (마지막 칸이 현재 분)
 * 기록이 없는 분은 개수 0, conns와 pending은 -1
 */
void stats_read(struct eg_stats_minute out[EG_STATS_MINUTES]);

#endif // EGRIX_STATS_H
