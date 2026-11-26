/**
 * 대시보드 로그인 인증
 * 아이디와 비밀번호는 상수 시간 비교로 확인
 */
#ifndef EGRIX_AUTH_H
#define EGRIX_AUTH_H

#define EG_AUTH_FIELD_LEN 128 // 아이디, 비밀번호 비교 버퍼 크기

// 계정 복사, 둘 중 하나라도 비어 있으면 인증 사용 안 함
void auth_init(const char *user, const char *password);

// 인증 사용 중이면 1
int auth_enabled(void);

// 아이디와 비밀번호가 모두 맞으면 1, 하나라도 틀리면 0
int auth_check(const char *user, const char *password);

// 메모리의 계정 정보 삭제
void auth_cleanup(void);

#endif // EGRIX_AUTH_H
