/**
 * 대시보드 화면 파일 전송 (web_root 디렉터리 아래 정적 파일)
 * 확장자 없는 화면 주소는 "/index.html"로 처리
 * 확장자로 Content-Type 결정
 * 디렉터리 밖 접근 방지: "..", 점으로 시작하는 이름, 허용 외 문자는 404
 */
#ifndef EGRIX_STATIC_H
#define EGRIX_STATIC_H

#define EG_STATIC_MAX_SIZE (1024 * 1024) // 파일 하나의 최대 크기

/**
 * root 아래 path 파일을 읽어 200 응답 전송
 * 반환값: 보낸 응답의 상태 코드 (없는 파일 404), 전송 전 실패 시 -1
 */
int static_send(int fd, const char *root, const char *path);

#endif // EGRIX_STATIC_H
