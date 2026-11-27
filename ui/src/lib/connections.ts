import type { Connection, EventTag } from "@/types/api";

const VERDICT_ORDER = { BLOCK: 0, REVIEW: 1, PENDING: 2, ALLOW: 3 };

// 판정 위험도 순, 같은 판정 안에서는 최근 연결이 위
export function sortConnections(list: Connection[]): Connection[] {
  return list.slice().sort((a, b) => {
    const byVerdict = VERDICT_ORDER[a.verdict] - VERDICT_ORDER[b.verdict];
    if (byVerdict !== 0)
      return byVerdict;
    return Date.parse(b.first_seen) - Date.parse(a.first_seen);
  });
}

export function severityClass(tag: EventTag): string {
  if (tag === "BLOCK" || tag === "ACTION")
    return "sev-block";
  if (tag === "REVIEW")
    return "sev-review";
  if (tag === "ERROR")
    return "sev-error";
  return "";
}
