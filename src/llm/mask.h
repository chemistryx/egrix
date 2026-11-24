/**
 * LLM 전송 전 cmdline 비밀 정보 마스킹
 * 대상: 비밀번호/토큰 계열 옵션 값, URL 사용자 비밀번호,
 * Bearer/Basic 인증 값, 알려진 API 키 접두사, 긴 무작위 문자열
 */
#ifndef EGRIX_MASK_H
#define EGRIX_MASK_H

#include <stddef.h>

#define EG_MASK "***"

// in을 공백 단위로 검사해 마스킹 결과를 out에 저장
void mask_cmdline(const char *in, char *out, size_t size);

#endif // EGRIX_MASK_H
