// 화면 공통 함수 (API 요청, 실시간 스트림, 표의 칸과 상세 행 생성)

export const RETRY_MS = 3000; // 스트림이 닫혔을 때 다시 연결하기까지 대기

// 판정이나 이벤트 종류에 따른 행 배경 클래스, 강조가 필요 없으면 ""
function severityClass(label) {
  if (label === "BLOCK" || label === "ACTION")
    return "sev-block";
  if (label === "REVIEW")
    return "sev-review";
  if (label === "ERROR")
    return "sev-error";
  return "";
}

export function markRow(tr, label, fresh) {
  const sev = severityClass(label);
  if (sev)
    tr.classList.add(sev);
  if (fresh)
    tr.classList.add("fresh");
}

export function setText(id, value) {
  document.getElementById(id).textContent = value;
}

/**
 * 태그, 속성, 자식으로 요소 생성 (문자열 자식은 텍스트 노드)
 * 감시 대상이 정한 값도 텍스트로만 들어가므로 XSS 걱정 없음
 */
export function el(tag, attrs, ...children) {
  const node = document.createElement(tag);
  for (const [name, value] of Object.entries(attrs))
    node.setAttribute(name, value);
  node.append(...children);
  return node;
}

/**
 * button으로 panel을 열고 닫음, 바깥을 누르거나 Esc를 누르면 닫힘
 * 반환값: 열림 상태를 바꾸는 함수 setOpen(open)
 */
export function setupPopover(button, panel) {
  const setOpen = (open) => {
    panel.hidden = !open;
    button.setAttribute("aria-expanded", String(open));
  };

  button.addEventListener("click", (e) => {
    e.stopPropagation();
    setOpen(panel.hidden);
  });
  document.addEventListener("click", (e) => {
    if (!panel.contains(e.target))
      setOpen(false);
  });
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape")
      setOpen(false);
  });
  return setOpen;
}

/**
 * API 응답 JSON 반환
 * 401이면 세션이 없거나 만료된 것이므로 로그인 화면으로 이동
 */
export async function getJson(url) {
  const res = await fetch(url);
  if (res.status === 401) {
    location.href = "/login.html";
    throw new Error("unauthorized");
  }
  return res.json();
}

let retryTimer = null; // 다시 연결 대기 중인 타이머

// 헤더의 끊김 배너 표시 (헤더가 없는 화면에서는 무시)
export function setConnected(connected) {
  const header = document.querySelector("egrix-header");
  if (header)
    header.setConnected(connected);
}

/**
 * /api/stream 연결, handlers는 SSE 이벤트 이름별 처리 함수
 * (data는 JSON 해석 후 전달)
 * 잠시 끊기면 브라우저가 Last-Event-ID로 자동 재접속
 * 재접속을 멈추면(로그인 만료 등) restart를 다시 호출
 * 헤더의 Reconnect 버튼은 기다리지 않고 바로 restart
 */
export function connectStream(url, handlers, restart) {
  const stream = new EventSource(url);
  stream.addEventListener("open", () => setConnected(true));
  stream.onerror = () => onStreamError(stream, restart);
  for (const [name, handle] of Object.entries(handlers)) {
    stream.addEventListener(name, (msg) => handle(JSON.parse(msg.data)));
  }

  setReconnect(() => {
    clearTimeout(retryTimer);
    stream.close();
    restart();
  });
  return stream;
}

/**
 * 재접속 중이면 끊김 배너 표시
 * 브라우저가 재접속을 멈춘 경우 상태를 확인해
 * 401이면 로그인 화면으로 이동(getJson), 그 외에는 restart로 처음부터 다시 연결
 */
async function onStreamError(stream, restart) {
  setConnected(false);
  if (stream.readyState !== EventSource.CLOSED)
    return;

  try {
    await getJson("/api/status");
  } catch (err) {
    // 데몬 응답 없음, 잠시 후 다시 연결
  }
  scheduleRetry(restart);
}

/**
 * 끊김 배너를 띄우고 RETRY_MS 뒤 restart 호출
 * 배너의 Reconnect를 누르면 기다리지 않고 바로 호출
 */
export function scheduleRetry(restart) {
  setConnected(false);
  clearTimeout(retryTimer);
  retryTimer = setTimeout(restart, RETRY_MS);
  setReconnect(() => {
    clearTimeout(retryTimer);
    restart();
  });
}

function setReconnect(handler) {
  const header = document.querySelector("egrix-header");
  if (header)
    header.onReconnect = handler;
}

// 푸터의 버전과 가동 시간 갱신 (스트림의 status 메시지)
export function setStatus(status) {
  const footer = document.querySelector("egrix-footer");
  if (footer)
    footer.setStatus(status);
}

// assets/icons의 아이콘 (CSS .icon-이름, 색은 글자색을 따름)
export function icon(name) {
  return el("span", { class: `icon icon-${name}`, "aria-hidden": "true" });
}

/**
 * 텍스트 칸 생성
 * 프로세스 이름 등은 감시 대상이 정한 값이므로 textContent로만 넣음
 * (XSS 방지)
 */
export function cell(text, title) {
  const td = document.createElement("td");
  td.textContent = text;
  if (title)
    td.title = title;
  return td;
}

// 판정(BLOCK 등)이나 이벤트 종류(ACTION, ERROR 등)를 색 배지로 표시
export function badgeCell(label) {
  const badge = document.createElement("span");
  badge.className = `badge v-${label.toLowerCase()}`;
  badge.textContent = label;

  const td = document.createElement("td");
  td.appendChild(badge);
  return td;
}

/**
 * 상세 행 생성: 판정 이유(없으면 메시지)와 판단 근거 칩, 그 아래 프로세스 정보
 * item은 이벤트나 연결 (exe, cmdline, parent, cwd, local, signals, reason)
 */
export function detailRow(item, colspan) {
  const why = el("div", { class: "why" });
  const text = item.reason || item.message;
  if (text)
    why.append(el("p", { class: "reason" }, text));
  const signals = item.signals || [];
  if (signals.length > 0) {
    why.append(el("div", { class: "signals" },
                  ...signals.map((s) => el("span", { class: "signal" }, s))));
  }

  // 부모 체인 "bash <- sshd <- sshd"는 이름 사이를 화살표 아이콘으로 표시
  let chain = null;
  if (item.parent) {
    chain = el("span", { class: "chain" });
    item.parent.split(" <- ").forEach((name, i) => {
      if (i > 0)
        chain.append(icon("arrow-left"));
      chain.append(name);
    });
  }

  const dl = el("dl", {});
  const fields = [
    ["exe", item.exe],
    ["cmdline", item.cmdline],
    ["parent", chain],
    ["cwd", item.cwd],
    ["local", item.local],
  ];
  for (const [name, value] of fields) {
    if (value)
      dl.append(el("dt", {}, name), el("dd", {}, value));
  }

  const td = el("td", { colspan }, why, dl);
  return el("tr", { class: "detail" }, td);
}

/**
 * 줄을 클릭하면 상세 행을 펼치거나 접음
 * opened는 펼친 줄의 키 집합 (다시 그릴 때 상태 유지용)
 */
export function makeExpandable(tr, key, opened, makeDetail) {
  tr.classList.add("row");
  tr.classList.toggle("open", opened.has(key));
  tr.addEventListener("click", () => {
    const next = tr.nextElementSibling;
    if (opened.has(key)) {
      opened.delete(key);
      tr.classList.remove("open");
      if (next && next.classList.contains("detail"))
        next.remove();
      return;
    }
    opened.add(key);
    tr.classList.add("open");
    tr.after(makeDetail());
  });
}


/**
 * 이벤트 한 줄 생성, fresh는 실시간으로 도착한 이벤트 (강조 표시)
 * 시각은 "12:34:56", withDate면 "11-26 12:34:56"
 */
export function eventRow(ev, fresh, opened, withDate) {
  // ev.time 형식: "2026-11-26T12:34:56+09:00"
  let time = ev.time.slice(11, 19);
  if (withDate)
    time = `${ev.time.slice(5, 10)} ${time}`;

  // 판정 이벤트는 판정 이유, 그 외(PENDING, ACTION, ERROR)는 메시지
  const message = ev.reason || ev.message;

  const tr = document.createElement("tr");
  tr.append(
    cell(time),
    badgeCell(ev.tag),
    cell(ev.process, ev.exe),
    cell(ev.pid),
    cell(ev.remote),
    cell(ev.category || "-"),
    cell(message, message)
  );
  tr.cells[0].className = "time";
  tr.cells[2].className = "proc";
  tr.cells[3].className = "mono muted";
  tr.cells[4].className = "mono";
  tr.cells[6].className = "msg";
  markRow(tr, ev.tag, fresh);
  makeExpandable(tr, ev.id, opened, () => detailRow(ev, 7));
  return tr;
}
