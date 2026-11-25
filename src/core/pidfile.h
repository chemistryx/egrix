/**
 * PID 파일 잠금 (중복 실행 방지)
 * 파일 전체에 fcntl 쓰기 잠금을 걸고 종료할 때까지 유지
 * 비정상 종료 시 커널이 잠금 해제
 * fork한 자식에는 잠금이 상속되지 않으므로 데몬화 후 호출 필요
 */
#ifndef EGRIX_PIDFILE_H
#define EGRIX_PIDFILE_H

#include <sys/types.h>

/**
 * path를 열어 잠그고 현재 PID 기록
 * 반환값: 성공 0, 다른 프로세스가 잠금 보유 1 (holder에 해당 PID 저장),
 *   실패 -1 (errno 유지)
 */
int pidfile_lock(const char *path, pid_t *holder);

// PID 파일 삭제 후 잠금 해제, 잠근 적이 없으면 무시
void pidfile_unlock(void);

#endif // EGRIX_PIDFILE_H
