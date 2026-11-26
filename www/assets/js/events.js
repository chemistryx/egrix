import {
  connectStream, eventRow, getJson, scheduleRetry, setText, setUptime,
} from "./common.js";

const PAGE_SIZE = 100;
const VALIDATE_DELAY_MS = 300; // 입력이 멈춘 뒤 문법 검사까지 대기

const input = document.getElementById("filter");
const rows = document.getElementById("event-rows");
const listEnd = document.getElementById("list-end");
const opened = new Set(); // 상세를 펼친 이벤트 id

// 적용 중인 필터, 주소의 ?filter=로 유지 (새로고침, 북마크)
let filter = new URLSearchParams(location.search).get("filter") || "";
let stream = null;
let oldestId = 0; // 표에 있는 가장 오래된 이벤트 id (이전 기록 조회 기준)
let hasMore = false; // 더 오래된 기록이 남았는지
let loading = false;
let generation = 0; // 필터를 바꾸면 증가, 이전 필터의 늦은 응답 무시용
let validateTimer = null;
let validateSeq = 0; // 늦게 도착한 이전 문법 검사 결과 무시용

// 적용 중인 필터를 붙인 쿼리 문자열
function query(params) {
  const q = new URLSearchParams(params);
  if (filter)
    q.set("filter", filter);
  return q.toString();
}

// 입력창 색(valid 초록, invalid 빨강, "" 기본)과 오류 문구 표시
function setFilterState(state, message) {
  const box = document.getElementById("filter-box");
  box.classList.toggle("valid", state === "valid");
  box.classList.toggle("invalid", state === "invalid");
  setText("filter-error", message);
  document.getElementById("filter-error").hidden = message === "";
}

/**
 * 서버에 한 건만 조회해 필터 문법 검사 (파서는 서버 한 곳에만 있음)
 * 반환값: 적용 가능하면 true
 */
async function validate(text) {
  const seq = ++validateSeq;
  if (text.trim() === "") {
    setFilterState("", "");
    return true;
  }

  let body;
  try {
    const q = new URLSearchParams({ limit: 1, filter: text });
    body = await getJson(`/api/events?${q}`);
  } catch (err) {
    return false;
  }
  if (seq !== validateSeq)
    return false; // 그 사이 입력이 바뀜

  if (body.status)
    setFilterState("valid", "");
  else
    setFilterState("invalid", body.error);
  return body.status;
}

// 적용 중인 필터와 같은 프리셋 칩 강조 (직접 입력한 식이면 강조 없음)
function updateChips() {
  for (const chip of document.querySelectorAll(".chips button"))
    chip.classList.toggle("active", chip.dataset.filter === filter);
}

// 표 아래 문구: 불러오는 중, 끝, 결과 없음
function updateListEnd() {
  const empty = rows.querySelector("tr.row") === null;
  if (loading)
    setText("list-end", "Loading...");
  else if (empty && filter)
    setText("list-end", "No matching events.");
  else if (empty)
    setText("list-end", "No events yet.");
  else if (!hasMore)
    setText("list-end", "No older events.");
  else
    setText("list-end", "");
}

function appendEvents(events) {
  for (const ev of events) {
    rows.appendChild(eventRow(ev, false, opened, true));
    oldestId = ev.id;
  }
}

function prependEvent(ev) {
  rows.prepend(eventRow(ev, true, opened, true));
  updateListEnd();
}

/**
 * 필터에 맞는 최신 페이지를 불러오고 그 이후 이벤트를 실시간 수신
 * 필터를 바꾸거나 스트림을 다시 연결할 때도 호출
 */
async function reload() {
  const gen = ++generation;
  if (stream !== null) {
    stream.close();
    stream = null;
  }

  let body;
  try {
    body = await getJson(`/api/events?${query({ limit: PAGE_SIZE })}`);
  } catch (err) {
    scheduleRetry(reload);
    return;
  }
  if (gen !== generation)
    return;

  rows.replaceChildren();
  opened.clear();
  if (!body.status) {
    setFilterState("invalid", body.error);
    hasMore = false;
    setText("list-end", "Fix the filter to see events.");
    return;
  }

  appendEvents(body.data.events);
  hasMore = body.data.has_more;
  updateListEnd();
  loadIfAtEnd();

  const url = `/api/stream?${query({ since: body.data.last_id })}`;
  stream = connectStream(url, {
    status: (data) => setUptime(data.uptime_sec),
    events: prependEvent,
  }, reload);
}

// 표의 가장 오래된 이벤트 이전 페이지를 아래에 이어 붙임
async function loadOlder() {
  if (loading || !hasMore)
    return;

  const gen = generation;
  loading = true;
  updateListEnd();
  try {
    const q = query({ before: oldestId, limit: PAGE_SIZE });
    const body = await getJson(`/api/events?${q}`);
    if (gen === generation && body.status) {
      appendEvents(body.data.events);
      hasMore = body.data.has_more;
    }
  } catch (err) {
    // 다시 스크롤하면 재시도
  }
  loading = false;
  updateListEnd();
  loadIfAtEnd();
}

// 표 끝이 화면 안에 있으면 이어서 불러오기 (짧은 페이지는 스크롤이 생기지 않음)
function loadIfAtEnd() {
  if (listEnd.getBoundingClientRect().top < window.innerHeight)
    loadOlder();
}

// 문법이 맞으면 필터를 적용하고 주소에도 기록
async function applyFilter(text) {
  if (!await validate(text))
    return;

  filter = text.trim();
  const url = new URL(location.href);
  if (filter)
    url.searchParams.set("filter", filter);
  else
    url.searchParams.delete("filter");
  history.replaceState(null, "", url);
  updateChips();
  reload();
}

function setupFilter() {
  input.value = filter;
  if (filter)
    validate(filter);
  updateChips();

  input.addEventListener("input", () => {
    clearTimeout(validateTimer);
    validateTimer = setTimeout(() => validate(input.value),
                               VALIDATE_DELAY_MS);
  });
  document.getElementById("filter-form").addEventListener("submit", (e) => {
    e.preventDefault();
    clearTimeout(validateTimer);
    applyFilter(input.value);
  });
  for (const chip of document.querySelectorAll(".chips button")) {
    chip.addEventListener("click", () => {
      input.value = chip.dataset.filter;
      applyFilter(input.value);
    });
  }
}

// ? 버튼으로 문법 도움말 열고 닫기, 바깥 클릭이나 Esc로 닫기
function setupSyntaxHelp() {
  const button = document.getElementById("syntax-button");
  const popover = document.getElementById("syntax");
  const setOpen = (open) => {
    popover.hidden = !open;
    button.setAttribute("aria-expanded", String(open));
  };

  button.addEventListener("click", (e) => {
    e.stopPropagation();
    setOpen(popover.hidden);
  });
  document.addEventListener("click", (e) => {
    if (!popover.contains(e.target))
      setOpen(false);
  });
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape")
      setOpen(false);
  });
}

// 표 끝이 화면에 들어오면 이전 기록 이어 붙이기 (무한 스크롤)
function setupInfiniteScroll() {
  const observer = new IntersectionObserver((entries) => {
    if (entries[0].isIntersecting)
      loadOlder();
  });
  observer.observe(listEnd);
}

setupFilter();
setupSyntaxHelp();
setupInfiniteScroll();
reload();
