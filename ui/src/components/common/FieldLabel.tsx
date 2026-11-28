import { createContext, useContext } from "react";
import { Tooltip } from "@/components/common/Tooltip";
import { useTranslation, type MessageKey } from "@/i18n";
import { FILTER_FIELDS } from "@/lib/fields";

// 레이블 툴팁에 표시할 설명 문장 키
const HINTS: Partial<Record<MessageKey, MessageKey>> = {
  "field.judgedBy": "field.judgedByHint",
  "field.confidence": "field.confidenceHint",
  "incident.nft": "incident.nftHint",
  "incident.blocklisted": "incident.blocklistedHint",
};

// true이면 레이블 툴팁에 설명 대신 필터 필드 이름 표시
export const FilterNameContext = createContext(false);

export function FieldLabel({ label }: { label: MessageKey }) {
  const t = useTranslation();
  const showFilterName = useContext(FilterNameContext);
  const hint = HINTS[label];
  let tip = null;
  if (showFilterName) {
    const name = FILTER_FIELDS.find(([, key]) => key === label)?.[0];
    tip = name && <span className="mono">{name}</span>;
  } else if (hint) {
    tip = t(hint);
  }
  return <Tooltip text={tip}><span>{t(label)}</span></Tooltip>;
}
