/**
 * 최근 판정, 대응 이벤트 보관 링 버퍼 (대시보드용, 메모리 전용)
 * 가득 차면 가장 오래된 이벤트부터 덮어씀, 이벤트마다 1부터 증가하는 id 부여
 * 기록은 스캔, LLM 워커, 대응기 스레드, 조회는 웹 스레드 (mutex)
 * 새 이벤트 기록 시 core/notify로 웹 스레드에 알림
 */
#ifndef EGRIX_EVENT_RING_H
#define EGRIX_EVENT_RING_H

#include <stdint.h>
#include <time.h>

#include "core/logger.h"
#include "core/proc_brief.h"
#include "detect/detector.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_EVENT_RING_SIZE 5000
#define EG_EVENT_TAG_LEN 8
#define EG_EVENT_EXE_LEN 256

struct eg_event_record {
    uint64_t id;
    time_t time;
    int time_ms; // time의 밀리초 (0~999)
    enum eg_log_level level;
    char tag[EG_EVENT_TAG_LEN]; // PENDING, ALLOW, BLOCK, REVIEW, ACTION, ERROR
    pid_t pid;
    char comm[EG_COMM_LEN];
    char user[EG_USER_LEN];
    char exe[EG_EVENT_EXE_LEN];
    struct eg_proc_brief proc; // cmdline, 부모 체인, cwd
    struct eg_conn conn; // 주소와 포트
    int has_judgement; // 판정 이벤트면 1, 그 외(PENDING, ACTION 등)는 message만
    struct eg_judgement judgement;
    char message[EG_REASON_LEN];
    char message_ko[EG_REASON_KO_LEN]; // message의 한국어, 없으면 빈 문자열
};

/**
 * 이벤트 기록, id와 시각은 이 함수가 채움
 * judgement, message, message_ko는 각각 없으면 NULL
 */
void event_ring_push(enum eg_log_level level, const char *tag,
                     const struct eg_conn *c, const struct eg_proc_info *pi,
                     const struct eg_judgement *judgement,
                     const char *message, const char *message_ko);

/**
 * id가 since보다 큰 이벤트를 오래된 순으로 out에 최대 max개 복사
 * 반환값: 복사한 개수
 */
int event_ring_read_since(uint64_t since, struct eg_event_record *out,
                          int max);

struct eg_event_filter;

/**
 * id가 before보다 작고 f와 일치하는 이벤트를 최신 순으로 out에 최대 max개 복사
 * before가 0이면 가장 최근부터, f가 NULL이면 모든 이벤트
 * last_id에 마지막으로 기록한 id, has_more에 더 오래된 일치 이벤트 여부 저장
 * 반환값: 복사한 개수
 */
int event_ring_read_before(const struct eg_event_filter *f, uint64_t before,
                           struct eg_event_record *out, int max,
                           uint64_t *last_id, int *has_more);

/**
 * 소켓 inode가 같은 연결의 이벤트 중 최근 max개를 오래된 순으로 out에 복사
 * 반환값: 복사한 개수
 */
int event_ring_find_conn(unsigned long inode, struct eg_event_record *out,
                         int max);

// 마지막으로 기록한 이벤트 id, 기록이 없으면 0
uint64_t event_ring_last_id(void);

// 시작 이후 누적 이벤트 수 (링에서 밀려난 이벤트 포함)
struct eg_event_counts {
    uint64_t block;
    uint64_t review;
    uint64_t action;
    uint64_t error;
};

void event_ring_counts(struct eg_event_counts *out);

#endif // EGRIX_EVENT_RING_H
