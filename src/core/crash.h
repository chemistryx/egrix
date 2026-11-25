/**
 * fatal signal(SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT) 기록
 * 화면과 로그 파일에 "[시각][ERROR] fatal signal SIGSEGV, exiting" 기록 후
 * 설치 전의 동작(기본 동작 또는 AddressSanitizer 핸들러)으로 같은 시그널 재발생
 * 핸들러 안에서는 async-signal-safe 함수만 사용
 *   (clock_gettime, write, sigaction, raise)
 */
#ifndef EGRIX_CRASH_H
#define EGRIX_CRASH_H

// 핸들러 설치와 로컬 시간대 오프셋 계산, 로그 파일을 연 뒤 1회 호출
void crash_handler_install(void);

#endif // EGRIX_CRASH_H
