// 화면 공통 함수 (API 요청, 표의 칸과 상세 행 생성)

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

// ALLOW, PENDING은 Important only 필터에서 숨기는 줄
function isMinor(label) {
  return label === "ALLOW" || label === "PENDING";
}

export function markRow(tr, label, fresh) {
  const sev = severityClass(label);
  if (sev)
    tr.classList.add(sev);
  if (isMinor(label))
    tr.classList.add("minor");
  if (fresh)
    tr.classList.add("fresh");
}

// 상세 행은 원래 줄과 같이 숨겨지도록 minor 표시를 이어받음
export function attachDetail(tr, detail) {
  if (tr.classList.contains("minor"))
    detail.classList.add("minor");
  tr.after(detail);
}

export function setText(id, value) {
  document.getElementById(id).textContent = value;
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
 * 상세 행 생성, fields는 [이름, 값] 목록 (값이 비면 생략)
 * 값은 textContent로만 넣음 (XSS 방지)
 */
export function detailRow(fields, colspan) {
  const dl = document.createElement("dl");
  for (const [name, value] of fields) {
    if (!value)
      continue;
    const dt = document.createElement("dt");
    const dd = document.createElement("dd");
    dt.textContent = name;
    dd.textContent = value;
    dl.append(dt, dd);
  }

  const td = document.createElement("td");
  td.colSpan = colspan;
  td.appendChild(dl);

  const tr = document.createElement("tr");
  tr.className = "detail";
  tr.appendChild(td);
  return tr;
}

/**
 * 줄을 클릭하면 상세 행을 펼치거나 접음
 * opened는 펼친 줄의 키 집합 (다시 그릴 때 상태 유지용)
 */
export function makeExpandable(tr, key, opened, makeDetail) {
  tr.classList.add("row");
  tr.addEventListener("click", () => {
    const next = tr.nextElementSibling;
    if (opened.has(key)) {
      opened.delete(key);
      if (next && next.classList.contains("detail"))
        next.remove();
      return;
    }
    opened.add(key);
    attachDetail(tr, makeDetail());
  });
}

export function eventDetail(ev) {
  return detailRow([
    ["exe", ev.exe],
    ["cmdline", ev.cmdline],
    ["parent", ev.parent],
    ["cwd", ev.cwd],
    ["signals", ev.signals],
    ["reason", ev.reason],
    ["message", ev.message],
  ], 5);
}

// "LLM 0.92", "LLM(cached) 0.92", "rule", 판정 대기 중이면 "-"
export function judgedBy(conn) {
  if (conn.verdict === "PENDING")
    return "-";
  if (conn.source.startsWith("LLM"))
    return `${conn.source} ${conn.confidence.toFixed(2)}`;
  return conn.source;
}

// 판정 이벤트는 "LLM 0.92 c2" 형식, 그 외(ACTION, ERROR 등)는 메시지
function eventSummary(ev) {
  if (!ev.verdict)
    return ev.message;
  const parts = [judgedBy(ev)];
  if (ev.category)
    parts.push(ev.category);
  return parts.join(" ");
}

export function eventRow(ev, fresh, opened) {
  const tr = document.createElement("tr");
  tr.append(
    cell(ev.time.slice(11)),
    badgeCell(ev.tag),
    cell(`${ev.process} (${ev.pid})`, ev.exe),
    cell(ev.remote),
    cell(eventSummary(ev))
  );
  tr.cells[3].classList.add("mono");
  markRow(tr, ev.tag, fresh);
  makeExpandable(tr, ev.id, opened, () => eventDetail(ev));
  return tr;
}

// 로그인한 상태면 상단에 로그아웃 버튼 표시
export async function setupSession() {
  try {
    const body = await getJson("/api/session");
    document.getElementById("logout").hidden = body.data.user === null;
  } catch (err) {
    // 로그아웃 버튼 숨김 유지
  }
}
