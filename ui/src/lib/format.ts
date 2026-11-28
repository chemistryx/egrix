// "12s", "5m", "3h 12m", "2d 3h"
export function formatAge(sec: number): string {
  if (sec < 60)
    return `${sec}s`;
  if (sec < 3600)
    return `${Math.floor(sec / 60)}m`;
  if (sec < 86400)
    return `${Math.floor(sec / 3600)}h ${Math.floor(sec % 3600 / 60)}m`;
  return `${Math.floor(sec / 86400)}d ${Math.floor(sec % 86400 / 3600)}h`;
}

// 초 -> "17 minutes", "3 hours 12 minutes", "2 days 3 hours"
export function formatUptime(sec: number): string {
  const units: [string, number][] = [
    ["day", Math.floor(sec / 86400)],
    ["hour", Math.floor(sec % 86400 / 3600)],
    ["minute", Math.floor(sec % 3600 / 60)],
  ];
  const first = units.findIndex(([, n]) => n > 0);
  if (first < 0)
    return "under a minute";

  return units.slice(first, first + 2)
    .filter(([, n]) => n > 0)
    .map(([unit, n]) => `${n} ${unit}${n === 1 ? "" : "s"}`)
    .join(" ");
}

// Unix 초 -> 브라우저 시간대의 "HH:MM"
export function clock(sec: number): string {
  const d = new Date(sec * 1000);
  return `${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

/**
 * ISO 8601 시각 -> 브라우저 시간대의 "12:34:56"
 * withDate면 "2026-11-26 12:34:56", withMs면 초 뒤에 ".123"
 */
export function eventTime(iso: string, withDate: boolean,
                          withMs = false): string {
  const d = new Date(iso);
  let time = `${pad(d.getHours())}:${pad(d.getMinutes())}:` +
             pad(d.getSeconds());
  if (withMs)
    time += `.${String(d.getMilliseconds()).padStart(3, "0")}`;
  if (!withDate)
    return time;
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ` +
         time;
}

function pad(n: number): string {
  return String(n).padStart(2, "0");
}
