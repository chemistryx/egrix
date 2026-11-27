// egrixd API 응답 형식 (src/web/view.h, src/web/router.h와 같은 구조)

export type Verdict = "ALLOW" | "BLOCK" | "REVIEW" | "PENDING";

// 판정 이벤트는 판정, 그 외는 PENDING, ACTION, ERROR 등 이벤트 종류
export type EventTag = Verdict | "ACTION" | "ERROR" | (string & {});

export interface ProcFields {
  pid: number;
  process: string; // 실행 파일 이름, 읽을 수 없으면 comm
  comm: string;
  user: string;
  exe: string;
  cmdline: string;
  parent: string; // "bash <- sshd <- sshd"
  cwd: string;
  local: string;
  remote: string;
}

export interface JudgementFields {
  verdict: Verdict;
  source: string; // "rule", "LLM", "LLM(cached)", "user" 등
  confidence: number;
  category: string;
  signals: string[];
  reason: string;
}

// GET /api/connections, 스트림 connections 메시지의 연결 항목
export interface Connection extends ProcFields, JudgementFields {
  id: number; // 소켓 inode
  first_seen: string; // "2026-11-26T12:34:56+09:00"
}

// GET /api/events, 스트림 events 메시지의 이벤트 기록
export interface EgrixEvent extends ProcFields, Partial<JudgementFields> {
  id: number;
  conn_id: number; // 연결 항목의 id와 같은 소켓 inode
  time: string;
  level: string;
  tag: EventTag;
  message: string;
}

export type ConnectionChange =
  | { type: "added" | "modified"; conn: Connection }
  | { type: "removed"; id: number };

export interface Status {
  version: string;
  uptime_sec: number;
  counts: { block: number; review: number; action: number; error: number };
}

// GET /api/stats의 분 단위 칸, conns와 pending은 기록이 없으면 null
export interface Minute {
  t: number; // 분 시작 시각 (Unix 초)
  allow: number;
  review: number;
  block: number;
  conns: number | null;
  pending: number | null;
}

export interface EventPage {
  events: EgrixEvent[];
  last_id: number;
  has_more: boolean;
}

export type ApiResult<T> =
  | { status: true; data: T }
  | { status: false; error: string };
