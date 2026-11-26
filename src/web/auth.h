/**
 * 대시보드 로그인 인증과 세션
 * 아이디와 비밀번호는 상수 시간 비교로 확인
 * 세션 함수는 웹 스레드 전용 (잠금 없음)
 */
#ifndef EGRIX_AUTH_H
#define EGRIX_AUTH_H

#define EG_AUTH_FIELD_LEN 128 // 아이디, 비밀번호 비교 버퍼 크기
#define EG_AUTH_TOKEN_LEN 65 // 무작위 32바이트의 16진수 + '\0'
#define EG_AUTH_MAX_SESSIONS 16
#define EG_AUTH_SESSION_SEC (12 * 3600) // 마지막 사용 후 만료 시간
#define EG_AUTH_MAX_FAILS 5 // 연속 실패 시 로그인 잠금
#define EG_AUTH_LOCK_SEC 30

enum eg_login_result {
    EG_LOGIN_OK,
    EG_LOGIN_FAIL,
    EG_LOGIN_LOCKED, // 연속 실패로 잠김
};

// 계정 복사, 둘 중 하나라도 비어 있으면 인증 사용 안 함
void auth_init(const char *user, const char *password);

// 인증 사용 중이면 1
int auth_enabled(void);

// 설정한 로그인 아이디, 인증을 쓰지 않으면 ""
const char *auth_user(void);

// 아이디와 비밀번호가 모두 맞으면 1, 하나라도 틀리면 0
int auth_check(const char *user, const char *password);

// 계정 확인 후 새 세션 토큰을 token(EG_AUTH_TOKEN_LEN)에 저장
enum eg_login_result auth_login(const char *user, const char *password,
                                char *token);

// 유효한 세션 토큰이면 1 (만료 시간 연장)
int auth_session_valid(const char *token);

void auth_logout(const char *token);

// 메모리의 계정 정보와 세션 삭제
void auth_cleanup(void);

#endif // EGRIX_AUTH_H
