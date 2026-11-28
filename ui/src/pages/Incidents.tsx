import { useNavigate } from "react-router";
import { Severity } from "@/components/incidents/Severity";
import { eventTime } from "@/lib/format";
import { summaryTitle } from "@/lib/incidents";
import { useLive } from "@/stores/live";
import "./Incidents.scss";

export function Incidents() {
  const incidents = useLive((s) => s.incidents);
  const navigate = useNavigate();
  const list = Object.values(incidents ?? {}).sort((a, b) => b.id - a.id);

  let empty = "";
  if (incidents === null)
    empty = "Loading...";
  else if (list.length === 0)
    empty = "No incidents yet.";

  return (
    <main>
      <title>Incidents | egrix</title>
      <section className="panel table-card incidents-table">
        <table>
          <thead>
            <tr>
              <th>Time</th>
              <th>Severity</th>
              <th>Incident</th>
              <th>Process</th>
              <th>PID</th>
              <th>Destination</th>
              <th>Blocked by</th>
              <th>Response</th>
            </tr>
          </thead>
          <tbody>
            {list.map((item) => (
              <tr key={item.id} className="link-row"
                  onClick={() => navigate(`/incidents/${item.id}`)}>
                <td className="time">{eventTime(item.time, true)}</td>
                <td>
                  <Severity severity={item.severity}
                            state={item.analysis_state} />
                </td>
                <td className="title">{summaryTitle(item)}</td>
                <td className="proc">{item.process}</td>
                <td className="mono muted">{item.pid}</td>
                <td className="mono">{item.remote}</td>
                <td>{item.source}</td>
                <td className="muted">
                  Killed {item.killed} of {item.victims}
                </td>
              </tr>
            ))}
          </tbody>
        </table>
        <p className="list-end">{empty}</p>
      </section>
    </main>
  );
}
