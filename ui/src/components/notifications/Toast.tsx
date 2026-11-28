import { useEffect, useState, type CSSProperties } from "react";
import { Link } from "react-router";
import { Toaster, toast } from "sonner";
import { Button } from "@/components/common/Button";
import { CodeText } from "@/components/common/CodeText";
import { Icon } from "@/components/common/Icon";
import {
  ReviewActions, type ReviewAction,
} from "@/components/connections/ReviewActions";
import { localized, useLang, useTranslation, type MessageKey } from "@/i18n";
import { summaryTitle } from "@/lib/incidents";
import { useLive } from "@/stores/live";
import type { EgrixEvent, IncidentSummary } from "@/types/api";
import "./Toast.scss";

const VISIBLE_TOASTS = 4;
const RESULT_MS = 1000; // 결과 문구 표시 시간
const INCIDENT_MS = 8000; // 차단 알림 표시 시간
const MESSAGE_MS = 4000; // 안내 문구 표시 시간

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
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const resultKey = resultText(decided, conn?.verdict, conn?.source);
  const result = resultKey === null ? null : t(resultKey);

  useEffect(() => {
    if (result === null)
      return;
    const timer = window.setTimeout(() => toast.dismiss(id), RESULT_MS);
    return () => window.clearTimeout(timer);
  }, [result, id]);

  return (
    <div className="toast">
      <div className="toast-head">
        <strong>{t("review.needed")}</strong>
        <Button variant="ghost" size="sm" iconOnly
                aria-label={t("common.dismiss")}
                onClick={() => toast.dismiss(id)}>
          <Icon name="close" />
        </Button>
      </div>
      <dl className="toast-meta">
        <dt>{t("field.process")}</dt>
        <dd>{ev.process} ({ev.pid})</dd>
        <dt>{t("field.destination")}</dt>
        <dd className="mono">{ev.remote}</dd>
      </dl>
      {confirming && result === null
        ? <p className="toast-reason">
            <strong className="toast-confirm">
              {t("review.confirmTitle")}
            </strong>
            {" "}{t("review.confirmBody")}
          </p>
        : <p className="toast-reason">
            <CodeText text={localized(lang, ev.reason, ev.reason_ko)} />
          </p>}
      {result === null
        ? <ReviewActions connId={ev.conn_id} compact onDecided={setDecided}
                         onConfirm={setConfirming} />
        : <p className="toast-result">{result}</p>}
    </div>
  );
}

// 결정 결과 문구 키, 아직 결정 전이면 null
function resultText(decided: ReviewAction | null, verdict?: string,
                    source?: string): MessageKey | null {
  if (decided === "block" || verdict === "BLOCK")
    return "review.resultBlocked";
  if (decided === "allow")
    return "review.resultAllowed";
  if (verdict === "ALLOW")
    return source === "timeout" ? "review.resultTimeout"
                                : "review.resultAllowed";
  if (verdict === undefined)
    return "review.resultClosed";
  return null;
}

// 한 줄 안내 문구, 잠시 표시 후 닫힘 (같은 문구는 하나만 표시)
export function notifyMessage(text: string) {
  toast.custom(() => <div className="toast toast-message">{text}</div>, {
    id: `message-${text}`,
    duration: MESSAGE_MS,
  });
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
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const type = summaryTitle(item, lang, t);
  return (
    <div className="toast">
      <div className="toast-head blocked">
        <strong>{t("common.blocked")}</strong>
        <Button variant="ghost" size="sm" iconOnly
                aria-label={t("common.dismiss")}
                onClick={() => toast.dismiss(id)}>
          <Icon name="close" />
        </Button>
      </div>
      <dl className="toast-meta">
        <dt>{t("incident.type")}</dt>
        <dd>{type}</dd>
        <dt>{t("field.process")}</dt>
        <dd>{item.process} ({item.pid})</dd>
        <dt>{t("field.destination")}</dt>
        <dd className="mono">{item.remote}</dd>
      </dl>
      <Link className="toast-link" to={`/incidents/${item.id}`}
            onClick={() => toast.dismiss(id)}>
        {t("incident.viewReport")}
      </Link>
    </div>
  );
}
