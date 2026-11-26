import { connectStream, setText, setUptime } from "./common.js";
import { ConnTable, sortConnections } from "./conntable.js";

const AGE_REFRESH_MS = 30000; // Open for를 다시 그리는 간격

const conns = new Map(); // id -> 연결 항목, 스트림의 connections 메시지로 갱신
const table = new ConnTable(document.getElementById("conn-rows"), true);
const chips = document.querySelectorAll("#verdict-chips button");
const search = document.getElementById("search");
let verdict = ""; // 선택한 판정 칩, ""이면 전체
let renderPending = false;

// 검색어가 프로세스, 사용자, 목적지, 실행 파일 중 하나에 들어 있으면 true
function matches(conn, query) {
  const text = `${conn.process} ${conn.user} ${conn.remote} ${conn.exe}`;
  return text.toLowerCase().includes(query);
}

// 칩마다 해당 판정의 연결 수, 선택한 칩 강조
function renderChips(list) {
  for (const chip of chips) {
    const v = chip.dataset.verdict;
    let n = list.length;
    if (v)
      n = list.filter((c) => c.verdict === v).length;
    chip.querySelector("span").textContent = n;
    chip.classList.toggle("active", v === verdict);
  }
}

function render() {
  const list = [...conns.values()];
  const query = search.value.trim().toLowerCase();
  const shown = sortConnections(list).filter((c) => {
    if (verdict && c.verdict !== verdict)
      return false;
    return query === "" || matches(c, query);
  });

  renderChips(list);
  table.render(shown, list);
  if (list.length === 0)
    setText("list-end", "No outbound connections.");
  else if (shown.length === 0)
    setText("list-end", "No matching connections.");
  else
    setText("list-end", "");
}

// 처음 동기화처럼 연달아 오는 변경은 다음 화면 갱신 때 한 번에 그림
function scheduleRender() {
  if (renderPending)
    return;
  renderPending = true;
  requestAnimationFrame(() => {
    renderPending = false;
    render();
  });
}

// connections 메시지 반영 (added, modified는 덮어쓰기, removed는 삭제)
function applyConnChange(change) {
  if (change.type === "removed")
    conns.delete(change.id);
  else
    conns.set(change.conn.id, change.conn);
  scheduleRender();
}

/**
 * /api/stream으로 연결 표 전체와 이후 변경을 받음
 * 재접속마다 전체를 다시 받으므로 열릴 때 표를 비움
 */
function start() {
  const stream = connectStream("/api/stream", {
    status: (data) => setUptime(data.uptime_sec),
    connections: applyConnChange,
  }, start);
  stream.onopen = () => {
    conns.clear();
    scheduleRender(); // 연결이 하나도 없어도 표 갱신
  };
}

for (const chip of chips) {
  chip.addEventListener("click", () => {
    verdict = chip.dataset.verdict;
    render();
  });
}
search.addEventListener("input", render);

setInterval(scheduleRender, AGE_REFRESH_MS);
start();
