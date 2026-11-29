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
  reason: string; // 판정 이유 (영어)
  reason_ko: string; // 판정 이유 (한국어)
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
  message_ko?: string;
}

export type ConnectionChange =
  | { type: "added" | "modified"; conn: Connection }
  | { type: "removed"; id: number };

export interface Status {
  version: string;
  mode: "enforcing" | "monitor"; // monitor면 kill, nft 생략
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

export type AnalysisState = "none" | "pending" | "done" | "failed";
export type Severity = "low" | "medium" | "high" | "critical";

// GET /api/incidents, 스트림 incidents 메시지의 보고서 요약
export interface IncidentSummary {
  id: number;
  time: string;
  conn_id: number; // 차단한 연결의 소켓 inode
  pid: number;
  process: string;
  user: string;
  remote: string;
  source: string; // 차단 계기: "rule", "LLM", "user", "blocklist" 등
  category: string;
  monitor: boolean;
  victims: number;
  killed: number;
  analysis_state: AnalysisState;
  severity: Severity | null; // 분석 전이면 null
  attack_type_en: string | null;
  attack_type_ko: string | null;
}

// kill 직전 스냅샷의 대상 프로세스 (읽기 실패 시 pid와 연결만)
export interface IncidentProcess {
  pid: number;
  ppid?: number;
  process?: string;
  comm?: string;
  user?: string;
  exe?: string;
  exe_deleted?: boolean;
  cmdline?: string;
  cwd?: string;
  connections: string[];
  killed: boolean | null; // monitor 모드면 null
}

// LLM 분석 (문장은 영어 _en, 한국어 _ko)
export interface IncidentAnalysis {
  severity: Severity;
  mitre: string[];
  attack_type_en: string;
  attack_type_ko: string;
  summary_en: string;
  summary_ko: string;
  impact_en: string;
  impact_ko: string;
  actions_en: string[];
  actions_ko: string[];
}

// GET /api/incidents?id=N
export interface Incident extends Omit<ProcFields, "comm"> {
  id: number;
  time: string;
  conn_id: number;
  judgement: JudgementFields;
  processes: IncidentProcess[];
  response: {
    monitor: boolean;
    victims: number;
    killed: number;
    nft: { target: string; ok: boolean; expires: string } | null;
    blocklisted: boolean;
  };
  timeline: EgrixEvent[];
  analysis_state: AnalysisState;
  analysis: IncidentAnalysis | null;
}

export type ApiResult<T> =
  | { status: true; data: T }
  | { status: false; error: string };
