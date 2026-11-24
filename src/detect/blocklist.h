/**
 * LLM이 차단한 프로그램 목록 (실행 경로 + cmdline)
 * 같은 프로그램이 다른 목적지로 재접속하면 LLM 없이 즉시 차단
 * (CDN, 도메인 기반 C2처럼 목적지 IP가 바뀌는 경우 대응)
 * 항목은 등록 후 ttl초 뒤 만료, 스레드 안전
 */
#ifndef EGRIX_BLOCKLIST_H
#define EGRIX_BLOCKLIST_H

#include "detect/detector.h"
#include "scan/proc_info.h"

#define EG_BLOCKLIST_SIZE 256

/**
 * 프로그램 등록, 가득 차면 만료가 가장 이른 항목 교체
 * cmdline까지 비교하므로 /usr/bin/python3 같은 공용 인터프리터 전체가
 * 차단되지 않음
 */
void blocklist_add(const struct eg_proc_info *pi, const struct eg_judgement *j,
                   int ttl);

// 등록된 프로그램이면 당시 판정을 out에 복사 후 0, 아니면 -1
int blocklist_match(const struct eg_proc_info *pi, struct eg_judgement *out);

#endif // EGRIX_BLOCKLIST_H
