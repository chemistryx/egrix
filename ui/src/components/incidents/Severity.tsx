import { useTranslation, type MessageKey } from "@/i18n";
import type { AnalysisState, Severity as SeverityLevel } from "@/types/api";
import "./Severity.scss";

const STATE_LABEL: Record<AnalysisState, MessageKey | null> = {
  none: null,
  pending: "incident.analyzing",
  done: null,
  failed: "incident.failedShort",
};

// 분석 결과의 심각도, 분석 전이면 분석 상태
export function Severity({ severity, state }: {
  severity: SeverityLevel | null;
  state: AnalysisState;
}) {
  const t = useTranslation();
  if (severity === null) {
    const key = STATE_LABEL[state];
    if (key === null)
      return <span className="muted">-</span>;
    return (
      <span className={`severity s-${state}`}>{t(key)}</span>
    );
  }
  return (
    <span className={`severity s-${severity}`}>
      {t(`severity.${severity}`)}
    </span>
  );
}
