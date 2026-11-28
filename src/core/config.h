/**
 * 데몬 설정 파일 (기본 conf/egrixd.conf)
 * 형식: "<키> <값>", '#' 이후는 주석
 * 허용 규칙은 policy_file이 가리키는 정책 파일에서 관리
 * 경로 값의 상대 경로는 읽을 때의 현재 디렉터리 기준 절대 경로로 변환
 */
#ifndef EGRIX_CONFIG_H
#define EGRIX_CONFIG_H

#include <limits.h>

#include "core/logger.h"

#define EG_DEFAULT_CONFIG "conf/egrixd.conf"
#define EG_DEFAULT_POLICY_FILE "conf/policy.conf"
#define EG_DEFAULT_BLOCK_TIMEOUT 3600
#define EG_DEFAULT_LLM_THRESHOLD 0.8
#define EG_DEFAULT_REVIEW_TIMEOUT 60
#define EG_DEFAULT_WEB_ADDR "127.0.0.1"
#define EG_DEFAULT_WEB_PORT 7749
#define EG_DEFAULT_WEB_ROOT "ui/dist"
#define EG_DEFAULT_PID_FILE "/run/egrixd.pid"
#define EG_DEFAULT_INCIDENT_DIR "/var/lib/egrix/incidents"
#define EG_ADDR_LEN 16 // IPv4 문자열 최대 길이 + 1
#define EG_WEB_USER_LEN 64
#define EG_WEB_PASSWORD_LEN 128

// 프로세스 일시정지(SIGSTOP) 범위
enum eg_hold_mode {
    EG_HOLD_NO,
    EG_HOLD_REVIEW, // REVIEW 판정부터 사용자 결정까지
    EG_HOLD_ALL, // LLM 판정 대기(PENDING)부터 사용자 결정까지
};

struct eg_config {
    int daemon; // 백그라운드 실행 여부 (monitor 모드 제외)
    char pid_file[PATH_MAX]; // 중복 실행 방지 잠금 파일 (monitor 모드 제외)
    char policy_file[PATH_MAX];
    int block_timeout; // nft 차단 유지 시간 (초)
    enum eg_hold_mode hold;
    int review_timeout; // 사용자 결정을 기다리는 시간 (초)
    int review_block; // 시간 안에 결정이 없으면 1: 차단, 0: 허용
    char incident_dir[PATH_MAX]; // 침해 분석 보고서 저장 디렉터리 (monitor 모드 제외)
    char api_key_file[PATH_MAX]; // OpenAI API 키 파일, 비어 있으면 LLM 미사용
    double llm_threshold; // LLM block을 실제 차단으로 실행하는 최소 confidence
    char web_addr[EG_ADDR_LEN]; // 대시보드 수신 주소, 루프백 외에는 외부 노출
    int web_port; // 대시보드 포트, 사용 중이면 시작 실패
    char web_root[PATH_MAX]; // 대시보드 화면 파일 디렉터리
    char web_user[EG_WEB_USER_LEN]; // 대시보드 로그인 계정 (필수)
    char web_password[EG_WEB_PASSWORD_LEN];
    enum eg_log_level log_level;
    char log_file[PATH_MAX]; // 로그 파일 경로, 비어 있으면 파일 기록 없음
    int syslog; // syslog 기록 여부
};

// 모든 항목을 기본값으로 초기화
void config_defaults(struct eg_config *out);

/**
 * 설정 파일을 읽어 기본값 위에 덮어씀
 * 알 수 없는 키, 잘못된 값은 경고 후 건너뜀
 * 반환값: 성공 0, 파일 열기 실패 시 -1
 */
int config_load(const char *path, struct eg_config *out);

#endif // EGRIX_CONFIG_H
