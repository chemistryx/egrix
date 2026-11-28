import { Badge } from "@/components/common/Badge";
import { ReviewActions } from "@/components/connections/ReviewActions";
import { DetailRow } from "@/components/table/DetailRow";
import { ExpandableRow } from "@/components/table/ExpandableRow";
import { eventTime } from "@/lib/format";
import { useLive } from "@/stores/live";
import type { EgrixEvent } from "@/types/api";

export const EVENT_COLUMNS = 7;

export function EventRow({ ev, fresh, open, onToggle, withDate }: {
  ev: EgrixEvent;
  fresh: boolean;
  open: boolean;
  onToggle: () => void;
  withDate: boolean;
}) {
  // 판정 이벤트는 판정 이유, 그 외(PENDING, ACTION, ERROR)는 메시지
  const message = ev.reason || ev.message;
  const conn = useLive((s) => ev.tag === "REVIEW"
                              ? s.connections[ev.conn_id] : undefined);
  return (
    <ExpandableRow
      tag={ev.tag}
      fresh={fresh}
      open={open}
      onToggle={onToggle}
      cells={
        <>
          <td className="time">{eventTime(ev.time, withDate)}</td>
          <td><Badge tag={ev.tag} /></td>
          <td className="proc" title={ev.exe}>{ev.process}</td>
          <td className="mono muted">{ev.pid}</td>
          <td className="mono">{ev.remote}</td>
          <td>{ev.category || "-"}</td>
          <td className="msg" title={message}>{message}</td>
        </>
      }
      detail={
        <DetailRow item={ev} colSpan={EVENT_COLUMNS}
                   actions={conn?.verdict === "REVIEW" &&
                            <ReviewActions connId={conn.id} />} />
      }
    />
  );
}
