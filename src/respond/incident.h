/**
 * 침해 분석 보고서: 차단을 실행할 때마다 사건 하나를 기록
 * kill 직전 대상 프로세스 스냅샷, 대응 결과, 같은 연결의 이벤트를 JSON으로 묶음
 * 사건마다 incident_dir/incident-<id>.json 파일 하나, 최근 EG_INCIDENT_KEEP건 유지
 * monitor 모드면 파일 없이 메모리에만 보관
 * LLM을 쓰면 생성 직후 분석 스레드가 요약, 공격 유형, 확인할 조치를 채움
 * 스냅샷, 생성은 대응기 스레드, 분석은 분석 스레드, 조회는 웹 스레드 (mutex)
 */
#ifndef EGRIX_INCIDENT_H
#define EGRIX_INCIDENT_H

#include <json-c/json.h>
#include <stdint.h>
#include <sys/types.h>

#include "detect/detector.h"
#include "scan/inode_map.h"
#include "scan/proc_info.h"
#include "scan/tcp_table.h"

#define EG_INCIDENT_KEEP 100
#define EG_INCIDENT_MAX_PROCS 32 // 보고서에 남기는 대상 프로세스 수
#define EG_INCIDENT_MAX_SOCKETS 8 // 프로세스마다 남기는 다른 연결 수

// 대응 결과
struct eg_incident_response {
    int monitor;
    int victims; // kill 대상 전체 수 (보고서에는 최대 EG_INCIDENT_MAX_PROCS개)
    const int *killed; // 스냅샷 순서대로 kill 성공 여부, monitor 모드면 NULL
    int nft_ok;
    int block_timeout;
};

/**
 * 저장 디렉터리 준비와 기존 보고서 불러오기 (monitor 모드면 메모리만 초기화)
 * 반환값: 성공 0, 디렉터리 생성 실패 -1
 */
int incident_init(const char *dir, int monitor);

/**
 * use_llm이면 분석 스레드 시작 (다른 스레드와 같이 시그널 차단 상태에서 호출)
 * 반환값: 성공 0, 스레드 생성 실패 -1
 */
int incident_start(int use_llm);

// 분석 스레드 종료 대기 후 보고서 해제 (LLM 요청은 llm_abort로 먼저 중단)
void incident_cleanup(void);

/**
 * kill 직전 대상 프로세스 정보와 각 프로세스의 다른 TCP 연결 기록
 * map은 대상 수집에 쓴 inode 맵 (소켓 inode -> pid)
 */
void incident_snapshot(const struct eg_inode_map *map, const pid_t *pids,
                       int n);

/**
 * 직전 스냅샷과 판정, 대응 결과, 같은 연결의 이벤트로 사건 생성 후 저장
 * 반환값: 사건 id, 실패 시 0
 */
uint64_t incident_create(const struct eg_conn *c, const struct eg_proc_info *pi,
                         const struct eg_judgement *j,
                         const struct eg_incident_response *resp);

/**
 * 최근 보고서 요약 목록 (최신 순)
 * 항목: id, time, conn_id, pid, process, user, remote, source, category,
 *   monitor, victims, killed, analysis_state,
 *   severity, attack_type_en, attack_type_ko (분석 전이면 null)
 */
json_object *incident_list(void);

// id 보고서 전체의 복사본, 없으면 NULL
json_object *incident_get(uint64_t id);

/**
 * since 이후 생성, 갱신된 보고서의 요약 목록 (오래된 순)
 * latest에 현재 변경 번호 저장 (다음 호출의 since)
 */
json_object *incident_changes(uint64_t since, uint64_t *latest);

#endif // EGRIX_INCIDENT_H
