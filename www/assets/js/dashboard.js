import {
  attachDetail, badgeCell, cell, detailRow, eventRow, getJson, judgedBy,
  makeExpandable, markRow, setText, setupSession,
} from "./common.js";

const RETRY_MS = 3000; // 스트림이 닫혔을 때 다시 연결하기까지 대기
const MAX_EVENTS = 200; // 화면에 남기는 최근 이벤트 수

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

// 초 -> "2d 3h", "3h 12m", "12m" 형식 (status를 받을 때만 갱신하므로 분 단위)
function formatUptime(sec) {
  const d = Math.floor(sec / 86400);
  const h = Math.floor(sec % 86400 / 3600);
  const m = Math.floor(sec % 3600 / 60);

  if (d > 0)
    return `${d}d ${h}h`;
  if (h > 0)
    return `${h}h ${m}m`;
  return `${m}m`;
}

// 데몬 응답 여부에 따라 상단 상태 표시 갱신
function setStatus(running, uptimeSec) {
  const status = document.getElementById("status");
  status.classList.toggle("ok", running);
  status.classList.toggle("down", !running);
  document.getElementById("status-text").textContent =
    running ? "running" : "disconnected";
  document.getElementById("uptime").textContent =
    running ? `up ${formatUptime(uptimeSec)}` : "";
}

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
      cell(conn.first_seen.slice(11)) // "2026-11-26T12:34:56" -> 시각만
    );
    tr.cells[3].classList.add("mono");
    rows.appendChild(tr);

    const key = conn.id;
    seen.add(key);
    markRow(tr, conn.verdict, seenConns !== null && !seenConns.has(key));
    makeExpandable(tr, key, openConns, () => connDetail(conn));
    if (openConns.has(key))
      attachDetail(tr, connDetail(conn));
  }

  seenConns = seen;
  setText("count-conn", list.length);
  setText("count-pending",
          list.filter((conn) => conn.verdict === "PENDING").length);
  document.getElementById("conn-title").textContent =
    `Connections (${list.length})`;
  document.getElementById("conn-empty").textContent =
    list.length === 0 ? "No outbound connections." : "";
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
  rows.prepend(eventRow(ev, fresh, openEvents));
  while (rows.querySelectorAll("tr.row").length > MAX_EVENTS)
    rows.lastElementChild.remove();
  document.getElementById("event-empty").textContent = "";
}

// 남아 있는 기록으로 타임라인을 채우고 마지막 id 반환
async function loadEvents() {
  const body = await getJson(`/api/events?limit=${MAX_EVENTS}`);
  if (!body.status)
    throw new Error(body.error);

  const events = body.data.events;
  document.getElementById("event-rows").replaceChildren();
  document.getElementById("event-empty").textContent =
    events.length === 0 ? "No events yet." : "";
  // 최신 순으로 오므로 오래된 것부터 맨 위에 쌓음
  for (let i = events.length - 1; i >= 0; i--)
    addEvent(events[i], false);
  return body.data.last_id;
}

/**
 * 기록을 불러온 뒤 /api/stream으로 상태, 연결 표, 새 이벤트를 실시간 수신
 * 잠시 끊기면 브라우저가 Last-Event-ID로 자동 재접속
 * 재접속마다 연결 표 전체를 다시 받으므로 열릴 때 표를 비움
 */
async function startStream() {
  let stream;
  try {
    const lastId = await loadEvents();
    stream = new EventSource(`/api/stream?since=${lastId}`);
  } catch (err) {
    setStatus(false, 0);
    setTimeout(startStream, RETRY_MS);
    return;
  }

  stream.onopen = () => {
    conns.clear();
    scheduleRender(); // 연결이 하나도 없어도 표 갱신
  };
  stream.onerror = () => onStreamError(stream);
  stream.addEventListener("status", (msg) => {
    applyStatus(JSON.parse(msg.data));
  });
  stream.addEventListener("connections", (msg) => {
    applyConnChange(JSON.parse(msg.data));
  });
  stream.addEventListener("events", (msg) => {
    addEvent(JSON.parse(msg.data), true);
  });
}

/**
 * 재접속 중이면 상단에 끊김 표시
 * 브라우저가 재접속을 멈춘 경우(로그인 만료 등) 상태를 확인해
 * 401이면 로그인 화면으로 이동(getJson), 그 외에는 처음부터 다시 연결
 */
async function onStreamError(stream) {
  setStatus(false, 0);
  if (stream.readyState !== EventSource.CLOSED)
    return;

  try {
    await getJson("/api/status");
  } catch (err) {
    // 데몬 응답 없음, 잠시 후 다시 연결
  }
  setTimeout(startStream, RETRY_MS);
}

// 타임라인 필터, 선택을 브라우저에 저장해 새로고침 후에도 유지
function setupFilter() {
  const box = document.getElementById("important-only");
  const rows = document.getElementById("event-rows");
  box.checked = localStorage.getItem("importantOnly") === "1";
  rows.classList.toggle("important-only", box.checked);

  box.addEventListener("change", () => {
    rows.classList.toggle("important-only", box.checked);
    localStorage.setItem("importantOnly", box.checked ? "1" : "0");
  });
}

setupFilter();
setupSession();
startStream();
