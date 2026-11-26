// 메인 화면의 최근 60분 통계 (수치 카드 추이 그래프, Activity 차트)

const SVG_NS = "http://www.w3.org/2000/svg";
const COUNTED = ["allow", "review", "block"]; // 분마다 세는 이벤트 종류

/**
 * /api/stats의 분 단위 칸을 들고 있다가 스트림 이벤트로 현재 분을 갱신
 * 브라우저와 서버의 시계가 달라도 분 경계는 서버 기준으로 맞춤
 */
export class MinuteStats {
  constructor() {
    this.minutes = [];
    this.offsetSec = 0; // 서버 시각 - 브라우저 시각
  }

  // GET /api/stats의 data.minutes (오래된 분부터, 마지막이 현재 분)
  load(minutes) {
    this.minutes = minutes.map((m) => ({ ...m }));
    const last = this.minutes[this.minutes.length - 1];
    this.offsetSec = last.t - this.nowMinute(0);
  }

  // 시계 차이를 반영한 현재 분의 시작 시각 (Unix 초)
  nowMinute(offsetSec) {
    const sec = Date.now() / 1000 + offsetSec;
    return Math.floor(sec / 60) * 60;
  }

  // 분이 바뀌었으면 오래된 칸을 버리고 빈 칸 추가
  roll() {
    if (this.minutes.length === 0)
      return;
    const now = this.nowMinute(this.offsetSec);
    for (let i = 0; i < this.minutes.length; i++) {
      const last = this.minutes[this.minutes.length - 1];
      if (last.t >= now)
        break;
      this.minutes.shift();
      this.minutes.push({
        t: last.t + 60, allow: 0, review: 0, block: 0,
        conns: null, pending: null,
      });
    }
  }

  current() {
    this.roll();
    return this.minutes[this.minutes.length - 1];
  }

  // 스트림 이벤트 하나를 현재 분에 더함 (ALLOW, REVIEW, BLOCK만)
  addEvent(tag) {
    const key = tag.toLowerCase();
    if (this.minutes.length > 0 && COUNTED.includes(key))
      this.current()[key]++;
  }

  // 현재 분의 열린 연결 수와 PENDING 수, 서버처럼 그 분의 최댓값 유지
  setConns(conns, pending) {
    if (this.minutes.length === 0)
      return;
    const m = this.current();
    m.conns = Math.max(m.conns ?? 0, conns);
    m.pending = Math.max(m.pending ?? 0, pending);
  }

  sum(key) {
    return this.minutes.reduce((total, m) => total + m[key], 0);
  }

  // 분별 값 목록, conns와 pending은 기록이 없는 분을 직전 값으로 채움
  series(key) {
    let previous = 0;
    return this.minutes.map((m) => {
      if (m[key] !== null)
        previous = m[key];
      return previous;
    });
  }
}

// 카드 바닥에 깔리는 추이 그래프 (선과 옅은 면)
export function drawSparkline(svg, values, stroke, fill) {
  const max = Math.max(1, ...values);
  const points = values.map((v, i) => {
    const x = (i / (values.length - 1)) * 100;
    const y = 22 - (v / max) * 20;
    return `${x.toFixed(1)},${y.toFixed(1)}`;
  }).join(" ");

  const area = document.createElementNS(SVG_NS, "polygon");
  area.setAttribute("points", `0,24 ${points} 100,24`);
  area.setAttribute("fill", fill);

  const line = document.createElementNS(SVG_NS, "polyline");
  line.setAttribute("points", points);
  line.setAttribute("fill", "none");
  line.setAttribute("stroke", stroke);
  line.setAttribute("stroke-width", "1.2");
  line.setAttribute("vector-effect", "non-scaling-stroke");

  svg.replaceChildren(area, line);
}

/**
 * 분당 이벤트 수를 판정별로 쌓은 막대 차트
 * 막대 높이는 가장 많은 분을 1, 2, 5 x 10^n으로 올림한 값 기준으로 비례
 * 기준선은 그 값과 절반 위치, 이벤트가 없는 분은 바닥에 자리 표시
 */
export function drawActivity(bars, grid, axis, minutes) {
  const totals = minutes.map((m) => m.allow + m.review + m.block);
  const max = niceCeil(Math.max(1, ...totals));
  drawGrid(grid, max, totals.every((n) => n === 0));

  const columns = minutes.map((m, i) => {
    const column = document.createElement("div");
    column.className = totals[i] === 0 ? "bar empty" : "bar";
    for (const key of COUNTED) {
      const part = document.createElement("div");
      part.className = `bar-${key}`;
      part.style.height = `${(m[key] / max) * 100}%`;
      column.appendChild(part);
    }
    return column;
  });
  bars.replaceChildren(...columns);

  // 60, 45, 30, 15분 전과 현재 분의 시각
  const labels = [0, 15, 30, 45, minutes.length - 1].map((i) => {
    const span = document.createElement("span");
    span.textContent = clock(minutes[i].t);
    return span;
  });
  axis.replaceChildren(...labels);
}

/**
 * 막대에 마우스를 올리면 그 분의 시각과 판정별 개수를 커서 옆에 표시
 * 가리키는 분의 칸은 옅은 배경으로 강조
 * getMinutes는 현재 그려진 분 목록을 돌려주는 함수
 */
export function setupActivityTooltip(chart, bars, getMinutes) {
  const time = document.createElement("strong");
  const values = {};
  const rows = COUNTED.map((key) => {
    const dot = document.createElement("i");
    dot.className = `bar-${key}`;
    values[key] = document.createElement("b");
    const row = document.createElement("div");
    row.append(dot, key, values[key]);
    return row;
  });
  const tip = document.createElement("div");
  tip.className = "chart-tip";
  tip.hidden = true;
  tip.append(time, ...rows);
  chart.appendChild(tip);

  let hovered = null;
  const setHovered = (column) => {
    if (hovered !== null)
      hovered.classList.remove("hover");
    hovered = column;
    if (column !== null)
      column.classList.add("hover");
  };

  bars.addEventListener("mousemove", (e) => {
    const column = e.target.closest(".bar");
    if (column === null)
      return;
    setHovered(column);
    const m = getMinutes()[[...bars.children].indexOf(column)];
    time.textContent = clock(m.t);
    for (const key of COUNTED)
      values[key].textContent = m[key];

    // 커서 오른쪽 위, 차트 오른쪽 끝에 닿으면 커서 왼쪽으로
    tip.hidden = false;
    const rect = chart.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const y = e.clientY - rect.top;
    let left = x + 14;
    if (left + tip.offsetWidth > chart.clientWidth)
      left = x - 14 - tip.offsetWidth;
    const top = Math.max(0, y - tip.offsetHeight - 10);
    tip.style.left = `${left}px`;
    tip.style.top = `${top}px`;
  });
  bars.addEventListener("mouseleave", () => {
    tip.hidden = true;
    setHovered(null);
  });
}

// 1, 2, 5, 10, 20, 50 ... 중 n 이상인 가장 작은 값
function niceCeil(n) {
  let base = 1;
  for (;;) {
    for (const step of [1, 2, 5]) {
      if (step * base >= n)
        return step * base;
    }
    base *= 10;
  }
}

/**
 * 최댓값과 절반 위치의 가로 기준선, 왼쪽에 눈금 숫자
 * 절반 값이 정수가 아니면(최댓값 1, 5 등) 절반 선은 생략
 * 60분 동안 이벤트가 없으면 가운데에 안내 문구
 */
function drawGrid(grid, max, empty) {
  const values = [max];
  if (Number.isInteger(max / 2))
    values.push(max / 2);

  const lines = values.map((value) => {
    const line = document.createElement("div");
    line.className = "grid-line";
    line.style.bottom = `${(value / max) * 100}%`;
    const label = document.createElement("span");
    label.textContent = value;
    line.appendChild(label);
    return line;
  });

  if (empty) {
    const note = document.createElement("p");
    note.className = "chart-empty";
    note.textContent = "No events in the last 60m";
    lines.push(note);
  }
  grid.replaceChildren(...lines);
}

// Unix 초 -> 브라우저 시간대의 "HH:MM"
function clock(sec) {
  const d = new Date(sec * 1000);
  const hh = String(d.getHours()).padStart(2, "0");
  const mm = String(d.getMinutes()).padStart(2, "0");
  return `${hh}:${mm}`;
}
