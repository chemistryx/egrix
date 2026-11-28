import type { MessageKey } from "@/i18n";

// 필터 필드 이름과 레이블 키 (필터 문법 도움말 표시 순서)
export const FILTER_FIELDS: [string, MessageKey][] = [
  ["event", "field.event"], ["process", "field.process"],
  ["pid", "field.pid"], ["user", "field.user"], ["exe", "field.exe"],
  ["cmdline", "field.cmdline"], ["source", "field.source"],
  ["destination", "field.destination"], ["sport", "field.sport"],
  ["dport", "field.dport"], ["category", "field.category"],
  ["judge", "field.judgedBy"], ["confidence", "field.confidence"],
  ["message", "field.message"],
];
