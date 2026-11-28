import { useState } from "react";
import { Badge } from "@/components/common/Badge";
import { DetailRow } from "@/components/table/DetailRow";
import { ExpandableRow, toggleId } from "@/components/table/ExpandableRow";
import { formatAge } from "@/lib/format";
import type { Connection } from "@/types/api";
import { ReviewActions } from "./ReviewActions";
import "./ConnectionTable.scss";

export function ConnectionTable({
  connections, withUser, fresh, now, empty, initialOpen,
}: {
  connections: Connection[];
  withUser: boolean;
  fresh: Record<number, true>;
  now: number; // Open for 기준 시각 (ms)
  empty: string;
  initialOpen?: number;
}) {
  const [opened, setOpened] = useState<Set<number>>(
    () => new Set(initialOpen === undefined ? [] : [initialOpen]));
  const colSpan = withUser ? 9 : 8;

  return (
    <>
      <table>
        <thead>
          <tr>
            <th>Verdict</th>
            <th>Process</th>
            <th>PID</th>
            {withUser && <th>User</th>}
            <th>Destination</th>
            <th>Category</th>
            <th>Judged by</th>
            <th>Confidence</th>
            <th className="right">Open for</th>
          </tr>
        </thead>
        <tbody>
          {connections.map((conn) => (
            <ExpandableRow
              key={conn.id}
              tag={conn.verdict}
              fresh={conn.id in fresh}
              open={opened.has(conn.id)}
              onToggle={() => setOpened((s) => toggleId(s, conn.id))}
              cells={<ConnCells conn={conn} withUser={withUser} now={now} />}
              detail={
                <DetailRow
                  item={conn}
                  colSpan={colSpan}
                  actions={conn.verdict === "REVIEW" &&
                           <ReviewActions connId={conn.id} />}
                />
              }
            />
          ))}
        </tbody>
      </table>
      <p className="list-end">{connections.length === 0 ? empty : ""}</p>
    </>
  );
}

function ConnCells({ conn, withUser, now }: {
  conn: Connection;
  withUser: boolean;
  now: number;
}) {
  const age = Math.max(0, Math.floor((now - Date.parse(conn.first_seen))
                                     / 1000));
  return (
    <>
      <td><Badge tag={conn.verdict} /></td>
      <td className="proc" title={conn.exe}>{conn.process}</td>
      <td className="mono muted">{conn.pid}</td>
      {withUser && <td>{conn.user}</td>}
      <td className="mono">{conn.remote}</td>
      <td>{conn.category || "-"}</td>
      <td>{conn.verdict === "PENDING" ? "-" : conn.source}</td>
      <Confidence conn={conn} />
      <td className="muted right">{formatAge(age)}</td>
    </>
  );
}

// LLM 판정이면 막대와 숫자, 규칙, 사용자 판정이나 판정 대기면 "-"
function Confidence({ conn }: { conn: Connection }) {
  if (conn.verdict === "PENDING" || !conn.source.startsWith("LLM"))
    return <td className="muted">-</td>;

  const width = `${Math.round(conn.confidence * 100)}%`;
  return (
    <td>
      <div className="conf">
        <span className="conf-bar">
          <span className={`conf-${conn.verdict.toLowerCase()}`}
                style={{ width }} />
        </span>
        {conn.confidence.toFixed(2)}
      </div>
    </td>
  );
}
