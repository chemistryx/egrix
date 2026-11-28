/**
 * 이벤트 기록을 거르는 필터 식 파싱
 *   event == BLOCK || event == REVIEW
 *   destination == 10.0.0.0/8 && dport == 4444
 *   process contains curl && !(user == root)
 *   curl  (필드 없는 단어는 주요 문자열 전체에서 검색)
 * 문자열 비교는 대소문자 구분 없음
 * 파싱 결과는 고정 크기 노드 배열에 저장 (동적 할당 없음)
 * 이벤트 기록과의 비교는 core/event_match에서 수행
 */
#ifndef EGRIX_EVENT_FILTER_H
#define EGRIX_EVENT_FILTER_H

#include <netinet/in.h>
#include <stddef.h>

#include "core/event_ring.h"

#define EG_FILTER_MAX_LEN 256
#define EG_FILTER_MAX_NODES 32
#define EG_FILTER_VALUE_LEN 128
#define EG_FILTER_ERR_LEN 96

enum eg_filter_field {
    EG_FIELD_EVENT,
    EG_FIELD_PROCESS,
    EG_FIELD_PID,
    EG_FIELD_USER,
    EG_FIELD_EXE,
    EG_FIELD_CMDLINE,
    EG_FIELD_SOURCE,
    EG_FIELD_DESTINATION,
    EG_FIELD_SPORT,
    EG_FIELD_DPORT,
    EG_FIELD_CATEGORY,
    EG_FIELD_JUDGE,
    EG_FIELD_CONFIDENCE,
    EG_FIELD_MESSAGE,
};

enum eg_filter_op {
    EG_OP_EQ,
    EG_OP_NE,
    EG_OP_CONTAINS,
    EG_OP_LT,
    EG_OP_LE,
    EG_OP_GT,
    EG_OP_GE,
};

enum eg_filter_node_type {
    EG_FNODE_AND,
    EG_FNODE_OR,
    EG_FNODE_NOT,
    EG_FNODE_CMP, // "필드 연산자 값" 비교
    EG_FNODE_TEXT, // 필드 없는 단어 검색
};

struct eg_filter_node {
    enum eg_filter_node_type type;
    int left; // 노드 번호, AND, OR, NOT에서 사용
    int right;
    enum eg_filter_field field; // CMP에서 사용
    enum eg_filter_op op;
    char text[EG_FILTER_VALUE_LEN]; // 문자열 값
    double number; // 숫자 필드 값
    int family; // 주소 필드 값 (AF_INET, AF_INET6)
    struct in6_addr addr; // IPv4는 앞 4바이트
    int prefix; // 주소 비교 비트 수 (CIDR)
};

struct eg_event_filter {
    struct eg_filter_node nodes[EG_FILTER_MAX_NODES];
    int count;
    int root; // 빈 필터면 -1 (모든 이벤트 일치)
};

/**
 * 필터 식을 f에 파싱, 빈 문자열은 모든 이벤트와 일치하는 필터로 처리
 * 반환값: 성공 0, 문법 오류 -1 (err에 "unknown field 'prot' at 1" 형식 문구)
 */
int event_filter_parse(const char *text, struct eg_event_filter *f,
                       char *err, size_t err_len);

#endif // EGRIX_EVENT_FILTER_H
