/**
 * REVIEW 판정 연결의 사용자 결정 (대시보드의 Allow, Block)
 * 결정은 판정 캐시에 저장, 같은 실행 파일과 목적지의 이후 연결에도 적용
 * 열린 연결의 표시 판정은 다음 스캔에서 갱신 (core/monitor)
 * 웹 스레드에서 호출 (같은 연결의 결정이 겹치지 않음)
 */
#ifndef EGRIX_REVIEW_H
#define EGRIX_REVIEW_H

enum eg_review_result {
    EG_REVIEW_OK,
    EG_REVIEW_NOT_FOUND, // 이미 닫힌 연결
    EG_REVIEW_NOT_AWAITING, // REVIEW 판정이 아니거나 이미 결정한 연결
    EG_REVIEW_QUEUE_FULL,
};

/**
 * inode 연결의 REVIEW 판정을 allow(1)면 ALLOW, 0이면 BLOCK으로 결정
 * BLOCK은 차단 큐에 추가
 * who는 이벤트 사유에 남길 사용자 이름
 */
enum eg_review_result review_decide(unsigned long inode, int allow,
                                    const char *who);

#endif // EGRIX_REVIEW_H
