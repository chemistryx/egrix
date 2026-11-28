import type { AnalysisState, Severity as SeverityLevel } from "@/types/api";
import "./Severity.scss";

const STATE_LABEL: Record<AnalysisState, string> = {
  none: "-",
  pending: "Analyzing...",
  done: "-",
  failed: "Analysis failed",
};

// 분석 결과의 심각도, 분석 전이면 분석 상태
export function Severity({ severity, state }: {
  severity: SeverityLevel | null;
  state: AnalysisState;
}) {
  if (severity === null)
    return <span className="severity-state">{STATE_LABEL[state]}</span>;
  return (
    <span className={`severity s-${severity}`}>
      {severity[0].toUpperCase() + severity.slice(1)}
    </span>
  );
}
