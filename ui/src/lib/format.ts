import type { MessageKey, Translate } from "@/i18n";

// "12s", "5m", "3h 12m", "2d 3h" (한국어 "3시간 12분")
export function formatAge(sec: number, t: Translate): string {
  if (sec < 60)
    return t("age.s", { n: sec });
  if (sec < 3600)
    return t("age.m", { n: Math.floor(sec / 60) });
  if (sec < 86400) {
    return t("age.hm", { h: Math.floor(sec / 3600),
                        m: Math.floor(sec % 3600 / 60) });
  }
  return t("age.dh", { d: Math.floor(sec / 86400),
                      h: Math.floor(sec % 86400 / 3600) });
}

// 초 -> "17 minutes", "3 hours 12 minutes", "2 days 3 hours" (큰 단위 두 개)
export function formatUptime(sec: number, t: Translate): string {
  const units: [MessageKey, MessageKey, number][] = [
    ["time.day", "time.days", Math.floor(sec / 86400)],
    ["time.hour", "time.hours", Math.floor(sec % 86400 / 3600)],
    ["time.minute", "time.minutes", Math.floor(sec % 3600 / 60)],
  ];
  const first = units.findIndex(([, , n]) => n > 0);
  if (first < 0)
    return t("time.underMinute");

  return units.slice(first, first + 2)
    .filter(([, , n]) => n > 0)
    .map(([one, many, n]) => t(n === 1 ? one : many, { n }))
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
