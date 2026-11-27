import type { EventTag, Minute } from "@/types/api";

export const COUNTED = ["allow", "review", "block"] as const;
export type CountedKey = typeof COUNTED[number];

const WINDOW_MINUTES = 60;

export interface StatsState {
  loaded: boolean;
  offsetSec: number; // 서버 시각 - 브라우저 시각
  byMinute: Record<number, Minute>; // 분 시작 시각(Unix 초)별 기록
}

export type StatsAction =
  | { type: "load"; minutes: Minute[]; loadedAt: number }
  | { type: "event"; tag: EventTag; time: string };

export const INITIAL_STATS: StatsState = {
  loaded: false,
  offsetSec: 0,
  byMinute: {},
};

export function statsReducer(state: StatsState,
                             action: StatsAction): StatsState {
  if (action.type === "load") {
    const byMinute: Record<number, Minute> = {};
    for (const m of action.minutes)
      byMinute[m.t] = m;
    const last = action.minutes[action.minutes.length - 1];
    return {
      loaded: true,
      offsetSec: last ? last.t - minuteOf(action.loadedAt / 1000) : 0,
      byMinute,
    };
  }

  const key = action.tag.toLowerCase() as CountedKey;
  if (!state.loaded || !COUNTED.includes(key))
    return state;
  // 분 경계는 이벤트에 찍힌 서버 시각 기준
  const t = minuteOf(Date.parse(action.time) / 1000);
  const m = state.byMinute[t] ?? emptyMinute(t);
  const byMinute: Record<number, Minute> = {};
  for (const [start, minute] of Object.entries(state.byMinute)) {
    if (Number(start) > t - WINDOW_MINUTES * 60)
      byMinute[Number(start)] = minute;
  }
  byMinute[t] = { ...m, [key]: m[key] + 1 };
  return { ...state, byMinute };
}

// nowMs가 속한 분까지 최근 60분, 기록이 없는 분은 0
export function statsWindow(state: StatsState, nowMs: number): Minute[] {
  if (!state.loaded)
    return [];
  // 화면 갱신 주기 사이에 새 분의 이벤트가 오면 그 분까지 포함
  const latest = Math.max(...Object.keys(state.byMinute).map(Number));
  const end = Math.max(minuteOf(nowMs / 1000 + state.offsetSec), latest);
  const minutes: Minute[] = [];
  for (let i = WINDOW_MINUTES - 1; i >= 0; i--) {
    const t = end - i * 60;
    minutes.push(state.byMinute[t] ?? emptyMinute(t));
  }
  return minutes;
}

// 분별 값 목록, conns와 pending은 기록이 없는 분을 직전 값으로 채움
export function series(minutes: Minute[],
                       key: keyof Omit<Minute, "t">): number[] {
  let previous = 0;
  return minutes.map((m) => {
    const value = m[key];
    if (value !== null)
      previous = value;
    return previous;
  });
}

export function sum(minutes: Minute[], key: CountedKey): number {
  return minutes.reduce((total, m) => total + m[key], 0);
}

function minuteOf(sec: number): number {
  return Math.floor(sec / 60) * 60;
}

function emptyMinute(t: number): Minute {
  return { t, allow: 0, review: 0, block: 0, conns: null, pending: null };
}
