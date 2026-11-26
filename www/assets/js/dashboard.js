import {
  RETRY_MS, badgeCell, cell, connectStream, detailRow, eventRow, getJson,
  judgedBy, makeExpandable, markRow, setStatus, setText, setupSession,
} from "./common.js";

const MAX_EVENTS = 50; // 화면에 남기는 최근 이벤트 수, 전체는 로그 페이지

// 상세를 펼친 줄 (연결 표는 다시 그려도 펼친 상태 유지)
const openConns = new Set();
const openEvents = new Set();

// 현재 연결 (id -> 연결 항목), 스트림의 connections 메시지로 갱신
const conns = new Map();
let renderPending = false;

// 직전 갱신에 있던 연결 (새 연결 강조용), 첫 갱신 전에는 null
let seenConns = null;

// 위험한 판정이 위로 오도록 정렬 순서
const VERDICT_ORDER = { BLOCK: 0, REVIEW: 1, PENDING: 2, ALLOW: 3 };

function applyStatus(data) {
  setStatus(true, data.uptime_sec);
  setText("count-block", data.counts.block);
  setText("count-review", data.counts.review);
}

function connDetail(conn) {
  return detailRow([
    ["exe", conn.exe],
    ["cmdline", conn.cmdline],
    ["parent", conn.parent],
    ["cwd", conn.cwd],
    ["local", conn.local],
    ["signals", conn.signals],
    ["reason", conn.reason],
  ], 7);
}

// 판정 위험도 순, 같은 판정 안에서는 최근 연결이 위
function sortConnections(list) {
  return list.slice().sort((a, b) => {
    const byVerdict = VERDICT_ORDER[a.verdict] - VERDICT_ORDER[b.verdict];
    if (byVerdict !== 0)
      return byVerdict;
    return b.first_seen.localeCompare(a.first_seen);
  });
}

function renderConnections(list) {
  const rows = document.getElementById("conn-rows");
  rows.replaceChildren();
  const seen = new Set();

  for (const conn of sortConnections(list)) {
    const tr = document.createElement("tr");
    tr.append(
      badgeCell(conn.verdict),
      cell(`${conn.process} (${conn.pid})`, conn.exe),
      cell(conn.user),
      cell(conn.remote),
      cell(judgedBy(conn)),
      cell(conn.category || "-"),
      cell(conn.first_seen.slice(11, 19)) // "...T12:34:56+09:00" -> 시각만
    );
    tr.cells[3].classList.add("mono");
    rows.appendChild(tr);

    const key = conn.id;
    seen.add(key);
    markRow(tr, conn.verdict, seenConns !== null && !seenConns.has(key));
    makeExpandable(tr, key, openConns, () => connDetail(conn));
    if (openConns.has(key))
      tr.after(connDetail(conn));
  }

  seenConns = seen;
  setText("count-conn", list.length);
  setText("count-pending",
          list.filter((conn) => conn.verdict === "PENDING").length);
  setText("conn-title", `Connections (${list.length})`);
  setText("conn-empty", list.length === 0 ? "No outbound connections." : "");
}

// connections 메시지 반영 (added, modified는 덮어쓰기, removed는 삭제)
function applyConnChange(change) {
  if (change.type === "removed")
    conns.delete(change.id);
  else
    conns.set(change.conn.id, change.conn);
  scheduleRender();
}

// 처음 동기화처럼 연달아 오는 변경은 다음 화면 갱신 때 한 번에 그림
function scheduleRender() {
  if (renderPending)
    return;
  renderPending = true;
  requestAnimationFrame(() => {
    renderPending = false;
    renderConnections([...conns.values()]);
  });
}

/**
 * 최신 이벤트를 맨 위에 추가하고 MAX_EVENTS를 넘는 오래된 줄 삭제
 * fresh는 실시간으로 도착한 이벤트 (강조 표시)
 */
function addEvent(ev, fresh) {
  const rows = document.getElementById("event-rows");
  rows.prepend(eventRow(ev, fresh, openEvents, false));
  while (rows.querySelectorAll("tr.row").length > MAX_EVENTS)
    rows.lastElementChild.remove();
  setText("event-empty", "");
}

// 최근 기록으로 타임라인을 채우고 마지막 id 반환
async function loadEvents() {
  const body = await getJson(`/api/events?limit=${MAX_EVENTS}`);
  if (!body.status)
    throw new Error(body.error);

  const events = body.data.events;
  document.getElementById("event-rows").replaceChildren();
  setText("event-empty", events.length === 0 ? "No events yet." : "");
  // 최신 순으로 오므로 오래된 것부터 맨 위에 쌓음
  for (let i = events.length - 1; i >= 0; i--)
    addEvent(events[i], false);
  return body.data.last_id;
}

/**
 * 기록을 불러온 뒤 /api/stream으로 상태, 연결 표, 새 이벤트를 실시간 수신
 * 재접속마다 연결 표 전체를 다시 받으므로 열릴 때 표를 비움
 */
async function start() {
  let lastId;
  try {
    lastId = await loadEvents();
  } catch (err) {
    setStatus(false, 0);
    setTimeout(start, RETRY_MS);
    return;
  }

  const stream = connectStream(`/api/stream?since=${lastId}`, {
    status: applyStatus,
    connections: applyConnChange,
    events: (ev) => addEvent(ev, true),
  }, start);
  stream.onopen = () => {
    conns.clear();
    scheduleRender(); // 연결이 하나도 없어도 표 갱신
  };
}

setupSession();
start();
