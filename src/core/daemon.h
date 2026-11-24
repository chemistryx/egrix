/**
 * 데몬화 (이중 fork)
 * daemon_begin: 터미널과 분리된 손자 프로세스로 전환,
 *   원래 프로세스는 준비 완료까지 대기
 * daemon_ready: 표준 입출력을 /dev/null로 돌리고 원래 프로세스에 성공 통지
 * 그 사이 시작 과정의 로그와 오류는 터미널에 그대로 출력
 * 손자가 daemon_ready 전에 종료되면 원래 프로세스는 exit 1
 */
#ifndef EGRIX_DAEMON_H
#define EGRIX_DAEMON_H

// 손자 프로세스에서 0 반환 (원래 프로세스는 반환하지 않고 종료), 실패 시 -1
int daemon_begin(void);

// 시작 완료 후 호출, 작업 디렉터리를 / 로 변경
void daemon_ready(void);

#endif // EGRIX_DAEMON_H
