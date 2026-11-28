import type { MessageKey, Translate } from "@/i18n";
import { localized, type Lang } from "@/i18n";
import type { Incident, IncidentSummary } from "@/types/api";

// 판정 분류의 표시 이름 반환 (llm.c CATEGORIES), 모르는 분류는 그대로 반환
export function categoryLabel(category: string, t: Translate): string {
  if (!category)
    return "";
  const key = `category.${category}` as MessageKey;
  const label = t(key);
  return label === key ? category : label;
}

/**
 * 사건 제목: LLM 분석의 공격 유형, 없으면 분류 이름
 * 분류도 없으면 "Blocked connection"
 */
function incidentTitle(attackType: string, category: string,
                       t: Translate): string {
  return attackType || categoryLabel(category, t) ||
         t("incident.fallbackTitle");
}

export function summaryTitle(item: IncidentSummary, lang: Lang,
                             t: Translate): string {
  return incidentTitle(
    localized(lang, item.attack_type_en ?? "", item.attack_type_ko ?? ""),
    item.category, t);
}

export function reportTitle(incident: Incident, lang: Lang,
                            t: Translate): string {
  const a = incident.analysis;
  return incidentTitle(localized(lang, a?.attack_type_en, a?.attack_type_ko),
                       incident.judgement.category, t);
}
