/**
 * 공통 로그 출력 "[ISO 8601 로컬 일시][레벨] 메시지"
 * 연결 이벤트는 레벨 뒤에 이벤트 종류 추가 "[일시][WARN][BLOCK] ..."
 * 연결 이벤트(event.c)와 같은 형식, 같은 출력 잠금 사용
 * 설정한 레벨 미만의 로그는 출력하지 않음 (기본 INFO)
 * 터미널 출력 시에만 태그 색상 적용
 * 로그 파일을 열면 같은 줄을 색상 없이 파일에도 기록
 * syslog를 켜면 시각과 레벨을 뺀 같은 줄을 레벨에 맞는 우선순위로 기록
 */
#ifndef EGRIX_LOGGER_H
#define EGRIX_LOGGER_H

/**
 * 로그 레벨 (낮은 순)
 * DEBUG: 정책/루프백/캐시 ALLOW, ALLOW 상세
 * INFO: PENDING, 새 LLM 판정 ALLOW, 시작/종료 안내
 * WARN: BLOCK, REVIEW, ACTION, 설정 경고
 * ERROR: LLM 호출 실패, 시스템 오류
 */
enum eg_log_level {
    EG_LOG_DEBUG,
    EG_LOG_INFO,
    EG_LOG_WARN,
    EG_LOG_ERROR,
};

void log_set_level(enum eg_log_level level);

// level이 현재 설정 이상이면 1
int log_enabled(enum eg_log_level level);

// 레벨 이름 ("DEBUG", "INFO", "WARN", "ERROR")
const char *log_level_name(enum eg_log_level level);

// "debug", "info", "warn", "error" -> 레벨, 알 수 없는 이름은 -1
int log_parse_level(const char *name, enum eg_log_level *out);

void log_debug(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_info(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/**
 * 로그 파일을 추가 모드로 열고 이후 출력을 함께 기록
 * 바로 위 디렉터리가 없으면 생성 (예: /var/log/egrix)
 * 반환값: 성공 0, 실패 -1 (errno 유지)
 */
int log_open_file(const char *path);

// 로그 파일 닫기, 열린 파일이 없으면 무시
void log_close_file(void);

// 로그 파일 fd, 없으면 -1 (시그널 핸들러에서 write()로 직접 기록할 때 사용)
int log_fd(void);

// syslog 기록 시작 (ident "egrixd", facility daemon)
void log_open_syslog(void);
void log_close_syslog(void);

/**
 * 여러 줄 출력용 잠금 (event.c 상세 블록 등)
 * 잠금 상태에서 log_head로 줄 시작 부분 출력 후 이어서 log_printf
 */
void log_lock(void);
void log_unlock(void);

// "[2026-11-24T15:59:50][WARN]" 출력 (뒤 공백 없음), log_lock 상태에서 호출
void log_head(enum eg_log_level level);

// 이벤트 종류 "[BLOCK]" 출력 (터미널이면 색상), log_lock 상태에서 호출
void log_tag(const char *tag);

// 표준 출력, 로그 파일, syslog에 함께 출력, log_lock 상태에서 호출
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif // EGRIX_LOGGER_H
