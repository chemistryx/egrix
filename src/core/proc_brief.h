/**
 * 대시보드 상세 표시용 프로세스 요약 (연결 표, 이벤트 기록 공용)
 * cmdline은 비밀 정보 마스킹 후 길이 제한
 * 부모 체인은 "bash <- sshd <- sshd" 형식
 */
#ifndef EGRIX_PROC_BRIEF_H
#define EGRIX_PROC_BRIEF_H

#include "scan/proc_info.h"

#define EG_BRIEF_CMDLINE_LEN 256
// EG_MAX_CHAIN개 이름과 " <- " 구분자
#define EG_BRIEF_PARENT_LEN (EG_MAX_CHAIN * (EG_CHAIN_NAME_LEN + 4))
#define EG_BRIEF_CWD_LEN 256

struct eg_proc_brief {
    char cmdline[EG_BRIEF_CMDLINE_LEN]; // 마스킹 후, 길면 끝을 "..."로 대체
    char parent[EG_BRIEF_PARENT_LEN]; // 부모 체인, 없으면 ""
    char cwd[EG_BRIEF_CWD_LEN];
};

// 프로세스 정보에서 요약 생성
void proc_brief_fill(const struct eg_proc_info *pi, struct eg_proc_brief *out);

#endif // EGRIX_PROC_BRIEF_H
