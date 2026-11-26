// 연결 표 공통 (메인의 연결 10개, Connections 페이지)

import {
  badgeCell, cell, detailRow, makeExpandable, markRow,
} from "./common.js";

// 위험한 판정이 위로 오도록 정렬 순서
const VERDICT_ORDER = { BLOCK: 0, REVIEW: 1, PENDING: 2, ALLOW: 3 };

// 신뢰도 막대 색 (판정 색)
const CONF_COLOR = { BLOCK: "#d6336c", REVIEW: "#e0a030", ALLOW: "#2f9e44" };

// 판정 위험도 순, 같은 판정 안에서는 최근 연결이 위
export function sortConnections(list) {
  return list.slice().sort((a, b) => {
    const byVerdict = VERDICT_ORDER[a.verdict] - VERDICT_ORDER[b.verdict];
    if (byVerdict !== 0)
      return byVerdict;
    return b.first_seen.localeCompare(a.first_seen);
  });
}

// "12s", "5m", "3h 12m", "2d 3h"
function formatAge(sec) {
  if (sec < 60)
    return `${sec}s`;
  if (sec < 3600)
    return `${Math.floor(sec / 60)}m`;
  if (sec < 86400)
    return `${Math.floor(sec / 3600)}h ${Math.floor(sec % 3600 / 60)}m`;
  return `${Math.floor(sec / 86400)}d ${Math.floor(sec % 86400 / 3600)}h`;
}

// LLM 판정이면 막대와 숫자, 규칙 판정이나 판정 대기면 "-"
function confidenceCell(conn) {
  const td = document.createElement("td");
  if (conn.verdict === "PENDING" || !conn.source.startsWith("LLM")) {
    td.className = "muted";
    td.textContent = "-";
    return td;
  }

  const fill = document.createElement("span");
  fill.style.width = `${Math.round(conn.confidence * 100)}%`;
  fill.style.background = CONF_COLOR[conn.verdict];
  const bar = document.createElement("span");
  bar.className = "conf-bar";
  bar.appendChild(fill);

  const box = document.createElement("div");
  box.className = "conf";
  box.append(bar, conn.confidence.toFixed(2));
  td.appendChild(box);
  return td;
}

/**
 * 연결 표 하나 (tbody), withUser면 PID 다음에 User 열
 * 다시 그려도 펼친 상세를 유지하고, 새로 생긴 연결만 강조
 * (필터나 개수 제한으로 새로 보이게 된 줄은 강조하지 않음)
 */
export class ConnTable {
  constructor(tbody, withUser) {
    this.tbody = tbody;
    this.withUser = withUser;
    this.opened = new Set(); // 상세를 펼친 연결 id
    this.known = null; // 직전에 그릴 때 있던 전체 연결 id, 처음에는 null
  }

  // shown은 정렬, 필터를 마친 표시할 연결, all은 전체 연결
  render(shown, all) {
    const now = Date.now();
    this.tbody.replaceChildren();

    for (const conn of shown) {
      const tr = this.row(conn, now);
      const fresh = this.known !== null && !this.known.has(conn.id);
      this.tbody.appendChild(tr);
      markRow(tr, conn.verdict, fresh);
      makeExpandable(tr, conn.id, this.opened, () => this.detail(conn));
      if (this.opened.has(conn.id))
        tr.after(this.detail(conn));
    }
    this.known = new Set(all.map((c) => c.id));
  }

  row(conn, now) {
    const opened = Date.parse(conn.first_seen);
    const age = Math.max(0, Math.floor((now - opened) / 1000));
    const cells = [
      badgeCell(conn.verdict),
      cell(conn.process, conn.exe),
      cell(conn.pid),
    ];
    if (this.withUser)
      cells.push(cell(conn.user));
    cells.push(
      cell(conn.remote),
      cell(conn.category || "-"),
      cell(conn.verdict === "PENDING" ? "-" : conn.source),
      confidenceCell(conn),
      cell(formatAge(age))
    );

    cells[1].className = "proc";
    cells[2].className = "mono muted";
    cells[cells.length - 5].className = "mono";
    cells[cells.length - 1].className = "muted right";

    const tr = document.createElement("tr");
    tr.append(...cells);
    return tr;
  }

  detail(conn) {
    return detailRow([
      ["exe", conn.exe],
      ["cmdline", conn.cmdline],
      ["parent", conn.parent],
      ["cwd", conn.cwd],
      ["local", conn.local],
      ["signals", conn.signals],
      ["reason", conn.reason],
    ], this.withUser ? 9 : 8);
  }
}
