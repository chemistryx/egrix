import {
  RETRY_MS, connectStream, eventRow, getJson, setStatus, setText,
  setupSession,
} from "./common.js";

const PAGE_SIZE = 100;
const VALIDATE_DELAY_MS = 300; // 입력이 멈춘 뒤 문법 검사까지 대기

const input = document.getElementById("filter");
const rows = document.getElementById("event-rows");
const more = document.getElementById("more");
const opened = new Set(); // 상세를 펼친 이벤트 id

// 적용 중인 필터, 주소의 ?filter=로 유지 (새로고침, 북마크)
let filter = new URLSearchParams(location.search).get("filter") || "";
let stream = null;
let oldestId = 0; // 표에 있는 가장 오래된 이벤트 id (Load older 기준)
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
  input.classList.toggle("valid", state === "valid");
  input.classList.toggle("invalid", state === "invalid");
  const box = document.getElementById("filter-error");
  box.textContent = message;
  box.hidden = message === "";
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

function appendEvents(events) {
  for (const ev of events) {
    rows.appendChild(eventRow(ev, false, opened, true));
    oldestId = ev.id;
  }
}

function prependEvent(ev) {
  rows.prepend(eventRow(ev, true, opened, true));
  setText("event-empty", "");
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
    setStatus(false, 0);
    setTimeout(reload, RETRY_MS);
    return;
  }
  if (gen !== generation)
    return;

  rows.replaceChildren();
  opened.clear();
  if (!body.status) {
    setFilterState("invalid", body.error);
    setText("event-empty", "Fix the filter to see events.");
    more.hidden = true;
    return;
  }

  const events = body.data.events;
  appendEvents(events);
  more.hidden = !body.data.has_more;
  setText("event-empty", events.length === 0 ? "No matching events." : "");

  const url = `/api/stream?${query({ since: body.data.last_id })}`;
  stream = connectStream(url, {
    status: (data) => setStatus(true, data.uptime_sec),
    events: prependEvent,
  }, reload);
}

// 표의 가장 오래된 이벤트 이전 페이지를 아래에 이어 붙임
async function loadOlder() {
  const gen = generation;
  more.disabled = true;
  try {
    const q = query({ before: oldestId, limit: PAGE_SIZE });
    const body = await getJson(`/api/events?${q}`);
    if (gen === generation && body.status) {
      appendEvents(body.data.events);
      more.hidden = !body.data.has_more;
    }
  } catch (err) {
    // 버튼을 다시 눌러 재시도
  }
  more.disabled = false;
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
  reload();
}

function setupFilter() {
  input.value = filter;
  if (filter)
    validate(filter);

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
  for (const button of document.querySelectorAll(".presets button")) {
    button.addEventListener("click", () => {
      input.value = button.dataset.filter;
      applyFilter(input.value);
    });
  }
  more.addEventListener("click", loadOlder);
}

setupFilter();
setupSession();
reload();
