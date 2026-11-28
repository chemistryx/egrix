/**
 * 다른 스레드의 변경을 poll 중인 웹 스레드에 알리는 pipe (self-pipe)
 * 보내는 쪽은 종류 값 1바이트를 기록, 읽는 쪽은 쌓인 종류를 비트로 모아 수신
 */
#ifndef EGRIX_NOTIFY_H
#define EGRIX_NOTIFY_H

#define EG_NOTIFY_EVENTS 0x1 // 새 이벤트 기록
#define EG_NOTIFY_CONNS 0x2 // 연결 목록 갱신
#define EG_NOTIFY_INCIDENTS 0x4 // 침해 분석 보고서 생성, 갱신

/**
 * pipe 생성 (양쪽 논블로킹), 다른 스레드 시작 전 1회 호출
 * 반환값: 성공 0, 실패 -1
 */
int notify_init(void);
void notify_close(void);

/**
 * kind(EG_NOTIFY_*) 알림 전송
 * pipe가 가득 차면 기록하지 않음 (읽지 않은 알림이 이미 대기 중)
 */
void notify_send(int kind);

// 읽는 쪽 fd, 읽기 가능해지면 알림 있음
int notify_fd(void);

// 쌓인 알림을 모두 읽어 비우고 받은 종류를 비트 OR로 반환
int notify_drain(void);

#endif // EGRIX_NOTIFY_H
