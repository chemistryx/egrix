/**
 * 앱 전체가 함께 쓰는 실시간 스트림(/api/stream) 하나와 그 상태
 * 연결 표, 침해 분석 보고서 요약, 데몬 상태, 끊김 여부, 로그인 사용자 보관
 * 이벤트와 새 보고서는 구독자에게 전달
 * 스트림이 닫히면 RETRY_MS 뒤 처음부터 다시 연결하고 epoch 증가
 */

import { create } from "zustand";
import { api, withQuery } from "@/lib/client";
import type {
  Connection, ConnectionChange, EgrixEvent, EventPage, IncidentSummary, Status,
} from "@/types/api";

const RETRY_MS = 3000;
const FRESH_MS = 1800; // CSS tr.fresh 애니메이션 길이

interface LiveState {
  connected: boolean;
  epoch: number; // 스트림을 열 때마다 증가, 바뀌면 화면이 초기 데이터 재조회
  status: Status | null;
  user: string | null;
  synced: boolean; // 연결 표를 한 번이라도 받았으면 true
  connections: Record<number, Connection>;
  fresh: Record<number, true>; // 처음 받은 뒤에 새로 생긴 연결
  incidents: Record<number, IncidentSummary> | null; // 불러오기 전이면 null
}

export const useLive = create<LiveState>(() => ({
  connected: true,
  epoch: 0,
  status: null,
  user: null,
  synced: false,
  connections: {},
  fresh: {},
  incidents: null,
}));

type EventListener = (ev: EgrixEvent) => void;
type IncidentListener = (incident: IncidentSummary) => void;

const listeners = new Set<EventListener>();
const incidentListeners = new Set<IncidentListener>();
let source: EventSource | null = null;
let retryTimer = 0;
let started = false;

// 연결 표 변경은 다음 화면 갱신 때 한 번에 반영
let pending: ConnectionChange[] = [];
let clearOnFlush = false;
let frame = 0;
let primed = false;
const seen = new Set<number>();

// 로그인 후 화면에서 1회 호출, 여러 번 불러도 한 번만 시작
export function startLive() {
  if (started)
    return;
  started = true;
  api.get<{ user: string | null }>("/api/session")
    .then((session) => useLive.setState({ user: session.user }))
    .catch(() => {});
  connect();
}

export function reconnect() {
  window.clearTimeout(retryTimer);
  connect();
}

// 스트림의 새 이벤트 구독, 반환값은 구독 해제 함수
export function subscribeEvents(listener: EventListener): () => void {
  listeners.add(listener);
  return () => listeners.delete(listener);
}

// 스트림으로 새로 생긴 보고서 구독 (분석 완료 같은 갱신은 제외)
export function subscribeIncidents(listener: IncidentListener): () => void {
  incidentListeners.add(listener);
  return () => incidentListeners.delete(listener);
}

/**
 * load(초기 조회)와 구독을 함께 시작, load는 조회 결과의 last_id 반환
 * 조회 중 도착한 이벤트는 모아 두었다가 last_id 이후 것만 listener에 전달
 */
export function subscribeAfter(load: () => Promise<number>,
                               listener: EventListener): () => void {
  const early: EgrixEvent[] = [];
  let lastId: number | null = null;
  const unsubscribe = subscribeEvents((ev) => {
    if (lastId === null)
      early.push(ev);
    else if (ev.id > lastId)
      listener(ev);
  });
  load()
    .then((id) => {
      lastId = id;
      early.filter((ev) => ev.id > id).forEach(listener);
    })
    .catch(() => {});
  return unsubscribe;
}

async function connect() {
  source?.close();
  source = null;

  // 지금까지의 마지막 이벤트 다음부터 수신
  let lastId: number;
  try {
    const page = await api.get<EventPage>("/api/events",
                                          { params: { limit: 1 } });
    lastId = page.last_id;
  } catch {
    retryLater();
    return;
  }

  const es = new EventSource(withQuery("/api/stream", { since: lastId }));
  source = es;

  // 열릴 때마다 서버가 연결 표 전체를 다시 보내므로 비우고 시작
  es.addEventListener("open", () => {
    resetConnections();
    loadIncidents();
    useLive.setState((s) => ({ connected: true, synced: true,
                               epoch: s.epoch + 1 }));
  });
  es.addEventListener("status", (msg) => {
    useLive.setState({ status: parseMessage<Status>(msg) });
  });
  es.addEventListener("connections", (msg) => {
    queueChange(parseMessage<ConnectionChange>(msg));
  });
  es.addEventListener("incidents", (msg) => {
    upsertIncident(parseMessage<IncidentSummary>(msg));
  });
  es.addEventListener("events", (msg) => {
    const ev = parseMessage<EgrixEvent>(msg);
    listeners.forEach((listener) => listener(ev));
  });
  es.onerror = () => {
    useLive.setState({ connected: false });
    // 잠시 끊기면 브라우저가 Last-Event-ID로 다시 연결, 멈추면 처음부터
    if (es.readyState === EventSource.CLOSED)
      retryLater();
  };
}

// 데몬 상태 확인 (401이면 로그인 화면으로 이동) 후 다시 연결
function retryLater() {
  useLive.setState({ connected: false });
  api.get("/api/status").catch(() => {});
  window.clearTimeout(retryTimer);
  retryTimer = window.setTimeout(connect, RETRY_MS);
}

// SSE 메시지의 data(JSON) 해석
export function parseMessage<T>(msg: Event): T {
  return JSON.parse((msg as MessageEvent<string>).data) as T;
}

// 스트림이 열릴 때마다 목록 전체를 다시 받음 (끊긴 동안 생긴 보고서 포함)
function loadIncidents() {
  api.get<IncidentSummary[]>("/api/incidents")
    .then((list) => {
      const incidents: Record<number, IncidentSummary> = {};
      for (const item of list)
        incidents[item.id] = item;
      useLive.setState({ incidents });
    })
    .catch(() => {});
}

function upsertIncident(item: IncidentSummary) {
  const known = useLive.getState().incidents;
  const isNew = known !== null && !(item.id in known);
  useLive.setState((s) => ({
    incidents: { ...(s.incidents ?? {}), [item.id]: item },
  }));
  if (isNew)
    incidentListeners.forEach((listener) => listener(item));
}

function queueChange(change: ConnectionChange) {
  pending.push(change);
  scheduleFlush();
}

function resetConnections() {
  pending = [];
  clearOnFlush = true;
  scheduleFlush();
}

function scheduleFlush() {
  if (frame === 0)
    frame = requestAnimationFrame(flush);
}

function flush() {
  frame = 0;
  const changes = pending;
  pending = [];
  const added: number[] = [];

  useLive.setState((s) => {
    const connections = clearOnFlush ? {} : { ...s.connections };
    for (const change of changes) {
      if (change.type === "removed") {
        delete connections[change.id];
        continue;
      }
      const { id } = change.conn;
      if (!seen.has(id) && primed)
        added.push(id);
      seen.add(id);
      connections[id] = change.conn;
    }
    const fresh = { ...s.fresh };
    for (const id of added)
      fresh[id] = true;
    return { connections, fresh };
  });

  clearOnFlush = false;
  primed = true;
  if (added.length > 0)
    window.setTimeout(() => clearFresh(added), FRESH_MS);
}

function clearFresh(ids: number[]) {
  useLive.setState((s) => {
    const fresh = { ...s.fresh };
    for (const id of ids)
      delete fresh[id];
    return { fresh };
  });
}
