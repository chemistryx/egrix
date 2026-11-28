import { useRef, useState, type MouseEvent } from "react";
import { useTranslation } from "@/i18n";
import { classes } from "@/lib/classes";
import { clock } from "@/lib/format";
import { COUNTED } from "@/lib/stats";
import type { Minute } from "@/types/api";
import "./ActivityChart.scss";

interface Tip {
  index: number;
  left: number;
  top: number;
  flip: boolean; // 차트 오른쪽 절반이면 커서 왼쪽에 표시
}

export function ActivityChart({ minutes }: { minutes: Minute[] }) {
  const t = useTranslation();
  const chartRef = useRef<HTMLDivElement>(null);
  const [tip, setTip] = useState<Tip | null>(null);

  const totals = minutes.map((m) => m.allow + m.review + m.block);
  const max = niceCeil(Math.max(1, ...totals));
  const idle = totals.every((n) => n === 0);
  const gridValues = idle ? [] : [max];
  if (!idle && Number.isInteger(max / 2))
    gridValues.push(max / 2);

  const onMove = (e: MouseEvent<HTMLDivElement>, index: number) => {
    const chart = chartRef.current;
    if (chart === null || idle)
      return;
    const rect = chart.getBoundingClientRect();
    const left = e.clientX - rect.left;
    setTip({ index, left, top: e.clientY - rect.top,
             flip: left > rect.width / 2 });
  };

  const hovered = tip !== null ? minutes[tip.index] : null;
  const labels = minutes.length > 0
    ? [0, 15, 30, 45, minutes.length - 1].map((i) => clock(minutes[i].t))
    : [];

  return (
    <>
      <div className="chart" ref={chartRef}>
        <div className="grid" aria-hidden="true">
          {gridValues.map((value) => (
            <div key={value} className="grid-line"
                 style={{ bottom: `${(value / max) * 100}%` }}>
              <span>{value}</span>
            </div>
          ))}
          {idle && <p className="chart-empty">{t("dashboard.noEvents60m")}</p>}
        </div>
        <div className={idle ? "bars idle" : "bars"} role="img"
             aria-label={t("dashboard.activityLabel")}
             onMouseLeave={() => setTip(null)}>
          {minutes.map((m, i) => (
            <div key={m.t}
                 className={classes("bar", totals[i] === 0 && "empty",
                                    tip?.index === i && "hover")}
                 onMouseMove={(e) => onMove(e, i)}>
              {COUNTED.map((key) => (
                <div key={key} className={`bar-${key}`}
                     style={{ height: `${(m[key] / max) * 100}%` }} />
              ))}
            </div>
          ))}
        </div>
        {hovered && tip && (
          <div className={classes("chart-tip", tip.flip && "flip")}
               style={{ left: tip.left, top: tip.top }}>
            <strong>{clock(hovered.t)}</strong>
            {COUNTED.map((key) => (
              <div key={key}>
                <i className={`bar-${key}`} />{t(`tag.${key}`)}<b>{hovered[key]}</b>
              </div>
            ))}
          </div>
        )}
      </div>
      <div className="axis">
        {labels.map((label, i) => <span key={i}>{label}</span>)}
      </div>
    </>
  );
}

// 1, 2, 5, 10, 20, 50 ... 중 n 이상인 가장 작은 값
function niceCeil(n: number): number {
  let base = 1;
  for (;;) {
    for (const step of [1, 2, 5]) {
      if (step * base >= n)
        return step * base;
    }
    base *= 10;
  }
}
