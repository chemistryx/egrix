import type { Incident, IncidentSummary } from "@/types/api";

// 판정 분류의 표시 이름 (src/llm/llm.c CATEGORIES)
const CATEGORY_LABELS: Record<string, string> = {
  reverse_shell: "Reverse shell",
  c2: "C2 communication",
  exfiltration: "Data exfiltration",
  dropper: "Malware download",
  cryptominer: "Cryptominer",
  benign_service: "Benign service",
  unknown: "Suspicious connection",
};

/**
 * 사건 제목: LLM 분석의 공격 유형, 없으면 분류 이름
 * 분류도 없으면 "Blocked connection"
 */
export function incidentTitle(attackType: string | null | undefined,
                              category: string): string {
  return attackType || CATEGORY_LABELS[category] || "Blocked connection";
}

export function summaryTitle(item: IncidentSummary): string {
  return incidentTitle(item.attack_type_en, item.category);
}

export function reportTitle(incident: Incident): string {
  return incidentTitle(incident.analysis?.attack_type_en,
                       incident.judgement.category);
}
