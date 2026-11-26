import {
  connectStream, getJson, scheduleRetry, setText, setUptime,
} from "./common.js";
import {
  MinuteStats, drawActivity, drawSparkline, setupActivityTooltip,
} from "./charts.js";
import { ConnTable, sortConnections } from "./conntable.js";

const MAX_CONNS = 10; // 메인에 보여 주는 연결 수
const MAX_ATTENTION = 20; // Needs attention 목록 길이
const ATTENTION_FILTER = "tag == BLOCK || tag == REVIEW";
const AGE_REFRESH_MS = 30000; // Open for, 분 경계 다시 그리는 간격

const stats = new MinuteStats();
const conns = new Map(); // id -> 연결 항목, 스트림의 connections 메시지로 갱신
const table = new ConnTable(document.getElementById("conn-rows"), false);
let renderPending = false;

// 수치 카드, 추이 그래프, Activity 차트
function renderStats() {
  stats.roll();
  setText("count-block", stats.sum("block"));
  setText("count-review", stats.sum("review"));

  const spark = (id, key, stroke, fill) => {
    drawSparkline(document.getElementById(id), stats.series(key),
                  stroke, fill);
  };
  spark("spark-conn", "conns", "#8a94a0", "#f1f3f5");
  spark("spark-pending", "pending", "#8a94a0", "#f1f3f5");
  spark("spark-block", "block", "#d6336c", "#fdf1f5");
  spark("spark-review", "review", "#e0a030", "#fdf6e9");

  drawActivity(document.getElementById("activity-bars"),
               document.getElementById("activity-grid"),
               document.getElementById("activity-axis"), stats.minutes);
}

// 위험도 순으로 MAX_CONNS개만 표시, 카드와 통계에는 전체 개수
function renderConnections() {
  const list = [...conns.values()];
  const pending = list.filter((c) => c.verdict === "PENDING").length;
  table.render(sortConnections(list).slice(0, MAX_CONNS), list);

  setText("conn-count", list.length);
  setText("count-conn", list.length);
  setText("count-pending", pending);
  setText("conn-empty", list.length === 0 ? "No outbound connections." : "");
  stats.setConns(list.length, pending);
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
    renderConnections();
    renderStats();
  });
}

// Needs attention 항목: 판정, 프로세스, 목적지, 시각 / 판정 이유
function attentionItem(ev) {
  const badge = document.createElement("span");
  badge.className = `badge v-${ev.tag.toLowerCase()}`;
  badge.textContent = ev.tag;

  const head = document.createElement("div");
  head.className = "line";
  const proc = document.createElement("strong");
  proc.textContent = ev.process;
  const dest = document.createElement("span");
  dest.className = "mono muted";
  dest.textContent = ev.remote;
  const time = document.createElement("span");
  time.className = "time";
  time.textContent = ev.time.slice(11, 19);
  head.append(proc, dest, time);

  const reason = document.createElement("div");
  reason.className = "reason";
  reason.textContent = ev.reason || ev.message;
  reason.title = reason.textContent;

  const body = document.createElement("div");
  body.className = "body";
  body.append(head, reason);

  const item = document.createElement("div");
  item.className = "attention-item";
  item.append(badge, body);
  return item;
}

function addAttention(ev) {
  const list = document.getElementById("attention-list");
  list.prepend(attentionItem(ev));
  while (list.children.length > MAX_ATTENTION)
    list.lastElementChild.remove();
  setText("attention-empty", "");
}

/**
 * 최근 BLOCK, REVIEW로 Needs attention을 채우고 마지막 이벤트 id 반환
 * (스트림은 이 id 이후부터 이어 받음)
 */
async function loadAttention() {
  const q = new URLSearchParams({ limit: MAX_ATTENTION,
                                  filter: ATTENTION_FILTER });
  const body = await getJson(`/api/events?${q}`);
  if (!body.status)
    throw new Error(body.error);

  const events = body.data.events;
  document.getElementById("attention-list").replaceChildren();
  // 최신 순으로 오므로 오래된 것부터 맨 위에 쌓음
  for (let i = events.length - 1; i >= 0; i--)
    addAttention(events[i]);
  setText("attention-empty", events.length === 0 ? "Nothing to review." : "");
  return body.data.last_id;
}

function onEvent(ev) {
  stats.addEvent(ev.tag);
  if (ev.tag === "BLOCK" || ev.tag === "REVIEW")
    addAttention(ev);
  renderStats();
}

/**
 * Needs attention과 통계를 불러온 뒤 /api/stream으로 실시간 수신
 * 재접속마다 연결 표 전체를 다시 받으므로 열릴 때 표를 비움
 */
async function start() {
  let lastId;
  try {
    lastId = await loadAttention();
    const body = await getJson("/api/stats");
    stats.load(body.data.minutes);
  } catch (err) {
    scheduleRetry(start);
    return;
  }
  renderStats();

  const stream = connectStream(`/api/stream?since=${lastId}`, {
    status: (data) => setUptime(data.uptime_sec),
    connections: applyConnChange,
    events: onEvent,
  }, start);
  stream.onopen = () => {
    conns.clear();
    scheduleRender(); // 연결이 하나도 없어도 표 갱신
  };
}

const link = document.getElementById("attention-link");
link.href = `/events.html?${new URLSearchParams({ filter: ATTENTION_FILTER })}`;

setupActivityTooltip(document.querySelector(".chart"),
                     document.getElementById("activity-bars"),
                     () => stats.minutes);

// 이벤트가 없어도 Open for와 분 경계가 흐르도록 주기적으로 다시 그림
setInterval(scheduleRender, AGE_REFRESH_MS);
start();
