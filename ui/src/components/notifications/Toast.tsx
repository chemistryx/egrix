import { useEffect, useState, type CSSProperties } from "react";
import { Link } from "react-router";
import { Toaster, toast } from "sonner";
import { Button } from "@/components/common/Button";
import { Icon } from "@/components/common/Icon";
import {
  ReviewActions, type ReviewAction,
} from "@/components/connections/ReviewActions";
import { useLive } from "@/stores/live";
import type { EgrixEvent, IncidentSummary } from "@/types/api";
import "./Toast.scss";

const VISIBLE_TOASTS = 4;
const RESULT_MS = 1000; // 결과 문구 표시 시간
const INCIDENT_MS = 8000; // 차단 알림 표시 시간

// 화면 오른쪽 위 알림 영역, 여러 개면 겹쳐 쌓이고 마우스를 올리면 펼침
export function Toast() {
  return (
    <Toaster position="top-right" offset={16} gap={12}
             visibleToasts={VISIBLE_TOASTS}
             style={{ "--width": "360px" } as CSSProperties} />
  );
}

// REVIEW 판정이면 알림, 같은 연결의 알림은 하나만 유지
export function notifyReview(ev: EgrixEvent) {
  if (ev.tag !== "REVIEW")
    return;
  toast.custom((id) => <ReviewToast id={id} ev={ev} />, {
    id: `review-${ev.conn_id}`,
    duration: Infinity,
  });
}

// 결정(ALLOW, BLOCK)이 나거나 연결이 닫히면 결과를 잠시 보여 준 뒤 닫힘
function ReviewToast({ id, ev }: { id: string | number; ev: EgrixEvent }) {
  const conn = useLive((s) => s.connections[ev.conn_id]);
  const [decided, setDecided] = useState<ReviewAction | null>(null);
  const [confirming, setConfirming] = useState(false);
  const result = resultText(decided, conn?.verdict, conn?.source);

  useEffect(() => {
    if (result === null)
      return;
    const timer = window.setTimeout(() => toast.dismiss(id), RESULT_MS);
    return () => window.clearTimeout(timer);
  }, [result, id]);

  return (
    <div className="toast">
      <div className="toast-head">
        <strong>Review needed</strong>
        <Button variant="ghost" size="sm" iconOnly aria-label="Dismiss"
                onClick={() => toast.dismiss(id)}>
          <Icon name="close" />
        </Button>
      </div>
      <div className="toast-target">
        <span>{ev.process}</span>
        <span className="mono muted">{ev.remote}</span>
      </div>
      {confirming && result === null
        ? <p className="toast-reason">
            <strong className="toast-confirm">Block this connection?</strong>
            {" "}Kills the process and blocks the destination.
          </p>
        : <p className="toast-reason">{ev.reason}</p>}
      {result === null
        ? <ReviewActions connId={ev.conn_id} compact onDecided={setDecided}
                         onConfirm={setConfirming} />
        : <p className="toast-result">{result}</p>}
    </div>
  );
}

// 결정 결과 문구, 아직 결정 전이면 null
function resultText(decided: ReviewAction | null, verdict?: string,
                    source?: string): string | null {
  if (decided === "block" || verdict === "BLOCK")
    return "Blocked.";
  if (decided === "allow")
    return "Allowed.";
  if (verdict === "ALLOW")
    return source === "timeout" ? "No decision in time, allowed."
                                : "Allowed.";
  if (verdict === undefined)
    return "Connection closed.";
  return null;
}

// 새 침해 분석 보고서(차단 실행) 알림, 잠시 표시 후 닫힘
export function notifyIncident(item: IncidentSummary) {
  toast.custom((id) => <IncidentToast id={id} item={item} />, {
    id: `incident-${item.id}`,
    duration: INCIDENT_MS,
  });
}

function IncidentToast({ id, item }: {
  id: string | number;
  item: IncidentSummary;
}) {
  return (
    <div className="toast">
      <div className="toast-head blocked">
        <strong>Blocked</strong>
        <Button variant="ghost" size="sm" iconOnly aria-label="Dismiss"
                onClick={() => toast.dismiss(id)}>
          <Icon name="close" />
        </Button>
      </div>
      <div className="toast-target">
        <span>{item.process}</span>
        <span className="mono muted">{item.remote}</span>
      </div>
      <p className="toast-detail">{item.category || item.source}</p>
      <Link className="toast-link" to={`/incidents/${item.id}`}
            onClick={() => toast.dismiss(id)}>
        View incident report
      </Link>
    </div>
  );
}
