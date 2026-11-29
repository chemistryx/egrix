import { Link } from "react-router";
import { Badge } from "@/components/common/Badge";
import { CodeText } from "@/components/common/CodeText";
import { Tooltip } from "@/components/common/Tooltip";
import { ReviewActions } from "@/components/connections/ReviewActions";
import { DetailRow } from "@/components/table/DetailRow";
import { ExpandableRow } from "@/components/table/ExpandableRow";
import { localized, useLang, useTranslation } from "@/i18n";
import { eventTime } from "@/lib/format";
import { categoryLabel } from "@/lib/incidents";
import { useLive } from "@/stores/live";
import type { Connection, EgrixEvent, IncidentSummary } from "@/types/api";

export const EVENT_COLUMNS = 7;

export function EventHead() {
  const t = useTranslation();
  return (
    <thead>
      <tr>
        <th>{t("field.time")}</th>
        <th>{t("field.event")}</th>
        <th>{t("field.process")}</th>
        <th>{t("field.pid")}</th>
        <th>{t("field.destination")}</th>
        <th>{t("field.category")}</th>
        <th>{t("field.message")}</th>
      </tr>
    </thead>
  );
}

export function EventRow({
  ev, fresh, open, onToggle, withDate, withMs, incidentLink = true,
}: {
  ev: EgrixEvent;
  fresh: boolean;
  open: boolean;
  onToggle: () => void;
  withDate: boolean;
  withMs?: boolean;
  incidentLink?: boolean; // ACTION 상세 행의 보고서 링크 (보고서 화면에서는 끔)
}) {
  // 판정 이벤트는 판정 이유, 그 외(PENDING, ACTION, ERROR)는 메시지
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const message = localized(lang, ev.reason, ev.reason_ko) ||
                  localized(lang, ev.message, ev.message_ko);
  const conn = useLive((s) => ev.tag === "REVIEW"
                              ? s.connections[ev.conn_id] : undefined);
  const incidentId = useLive((s) => incidentLink && ev.tag === "ACTION"
                                    ? findIncident(s.incidents, ev.conn_id)
                                    : undefined);
  return (
    <ExpandableRow
      tag={ev.tag}
      fresh={fresh}
      open={open}
      onToggle={onToggle}
      cells={
        <>
          <td className="time">{eventTime(ev.time, withDate, withMs)}</td>
          <td><Badge tag={ev.tag} /></td>
          <Tooltip text={ev.exe}><td className="proc">{ev.process}</td></Tooltip>
          <td className="mono muted">{ev.pid}</td>
          <td className="mono">{ev.remote}</td>
          <td>{categoryLabel(ev.category ?? "", t) || "-"}</td>
          <Tooltip text={message}>
            <td className="msg"><CodeText text={message} /></td>
          </Tooltip>
        </>
      }
      detail={
        <DetailRow item={ev} colSpan={EVENT_COLUMNS}
                   actions={incidentActions(conn, incidentId)} />
      }
    />
  );
}

// 결정 대기 중인 REVIEW면 결정 버튼, 보고서가 있는 ACTION이면 보고서 링크
function incidentActions(conn: Connection | undefined,
                         incidentId: number | undefined) {
  if (conn?.verdict === "REVIEW")
    return <ReviewActions connId={conn.id} />;
  if (incidentId !== undefined)
    return <IncidentLink id={incidentId} />;
  return null;
}

function findIncident(incidents: Record<number, IncidentSummary> | null,
                      connId: number): number | undefined {
  return Object.values(incidents ?? {}).find((i) => i.conn_id === connId)?.id;
}

function IncidentLink({ id }: { id: number }) {
  const t = useTranslation();
  return (
    <Link className="incident-link" to={`/incidents/${id}`}>
      {t("events.viewIncident")}
    </Link>
  );
}
