import { useEffect, useState, type ReactNode } from "react";
import { Link, useParams } from "react-router";
import { Button } from "@/components/common/Button";
import { Icon } from "@/components/common/Icon";
import { EventHead, EventRow } from "@/components/events/EventRow";
import { Severity } from "@/components/incidents/Severity";
import { toggleId } from "@/components/table/ExpandableRow";
import { Chain } from "@/components/table/DetailRow";
import { ApiError, api } from "@/lib/client";
import { eventTime } from "@/lib/format";
import { reportTitle } from "@/lib/incidents";
import { useLive } from "@/stores/live";
import type { Incident, IncidentProcess } from "@/types/api";
import "./IncidentReport.scss";

export function IncidentReport() {
  const id = Number(useParams().id);
  // 목록의 분석 상태가 바뀌면(분석 완료) 다시 조회
  const state = useLive((s) => s.incidents?.[id]?.analysis_state);
  const [incident, setIncident] = useState<Incident | null>(null);
  const [error, setError] = useState("");

  useEffect(() => {
    api.get<Incident>("/api/incidents", { params: { id } })
      .then((data) => {
        setIncident(data);
        setError("");
      })
      .catch((e) => setError(e instanceof ApiError && e.status === 404
                             ? "Incident not found." : "Request failed."));
  }, [id, state]);

  if (incident === null) {
    return (
      <main>
        <BackLink />
        <p className="list-end">{error || "Loading..."}</p>
      </main>
    );
  }

  return (
    <main className="report">
      <title>{`${reportTitle(incident)} | egrix`}</title>
      <BackLink />
      <Header incident={incident} />
      <Analysis incident={incident} />
      <div className="report-grid">
        <Overview incident={incident} />
        <Judgement incident={incident} />
        <Response incident={incident} />
      </div>
      <Processes list={incident.processes} />
      <Timeline incident={incident} />
    </main>
  );
}

function BackLink() {
  return (
    <Link className="back" to="/incidents">
      <Icon name="arrow-left" />
      Incidents
    </Link>
  );
}

function Header({ incident }: { incident: Incident }) {
  const download = () => {
    const text = JSON.stringify(incident, null, 2);
    const url = URL.createObjectURL(new Blob([text],
                                             { type: "application/json" }));
    const a = document.createElement("a");
    a.href = url;
    a.download = `incident-${incident.id}.json`;
    a.click();
    URL.revokeObjectURL(url);
  };

  return (
    <div className="report-head">
      <div>
        <h1>
          {reportTitle(incident)}
          <span className="report-id">#{incident.id}</span>
        </h1>
        <dl className="report-meta">
          {incident.analysis_state !== "none" && (
            <>
              <dt>Severity</dt>
              <dd>
                <Severity severity={incident.analysis?.severity ?? null}
                          state={incident.analysis_state} />
              </dd>
            </>
          )}
          <dt>Process</dt>
          <dd>{incident.process} ({incident.pid})</dd>
          <dt>Destination</dt>
          <dd className="mono">{incident.remote}</dd>
          <dt>Recorded</dt>
          <dd>{eventTime(incident.time, true)}</dd>
        </dl>
      </div>
      <Button onClick={download}>Download JSON</Button>
    </div>
  );
}

function Analysis({ incident }: { incident: Incident }) {
  const a = incident.analysis;
  let body: ReactNode;
  if (a !== null) {
    body = (
      <>
        <p>{a.summary_en}</p>
        <h4>Impact</h4>
        <p>{a.impact_en}</p>
        {a.mitre.length > 0 && (
          <>
            <h4>MITRE ATT&CK</h4>
            <div className="chips-static">
              {a.mitre.map((t) => <span key={t} className="mono">{t}</span>)}
            </div>
          </>
        )}
        <h4>Recommended checks</h4>
        <ol>{a.actions_en.map((x, i) => <li key={i}>{x}</li>)}</ol>
      </>
    );
  } else {
    const text = {
      none: "LLM analysis is not available (no API key).",
      pending: "Analyzing the incident...",
      failed: "Analysis failed.",
      done: "",
    }[incident.analysis_state];
    body = <p className="muted">{text}</p>;
  }

  return (
    <section className="panel analysis">
      <h2>Analysis</h2>
      {body}
    </section>
  );
}

function Fields({ rows }: { rows: [string, ReactNode][] }) {
  return (
    <dl className="fields">
      {rows.filter(([, v]) => v !== "" && v !== null && v !== undefined)
           .map(([k, v]) => (
             <div key={k} className="field">
               <dt>{k}</dt>
               <dd>{v}</dd>
             </div>
           ))}
    </dl>
  );
}

function Overview({ incident }: { incident: Incident }) {
  return (
    <section className="panel">
      <h2>Connection</h2>
      <Fields rows={[
        ["process", `${incident.process} (${incident.pid})`],
        ["user", incident.user],
        ["exe", incident.exe],
        ["parent", incident.parent && <Chain parent={incident.parent} />],
        ["cwd", incident.cwd],
        ["source", incident.local],
        ["destination", incident.remote],
      ]} />
    </section>
  );
}

function Judgement({ incident }: { incident: Incident }) {
  const j = incident.judgement;
  return (
    <section className="panel">
      <h2>Judgement</h2>
      <p className="judgement-reason">{j.reason}</p>
      <Fields rows={[
        ["blocked by", j.source],
        ["confidence", j.confidence.toFixed(2)],
        ["category", j.category],
      ]} />
      {j.signals.length > 0 && (
        <div className="chips-static">
          {j.signals.map((s, i) => <span key={i}>{s}</span>)}
        </div>
      )}
    </section>
  );
}

function Response({ incident }: { incident: Incident }) {
  const r = incident.response;
  return (
    <section className="panel">
      <h2>Response</h2>
      <Fields rows={[
        ["processes", `${r.killed} of ${r.victims} killed`],
        ["nft", r.nft && `${r.nft.target} ${r.nft.ok ? "blocked" : "failed"}`],
        ["expires", r.nft?.ok ? eventTime(r.nft.expires, true) : ""],
        ["blocklist", r.blocklisted
          ? "Program added, other destinations are also blocked" : ""],
      ]} />
    </section>
  );
}

// 종료 대상 프로세스: 연결을 가진 프로세스와 자손, 결과는 Killed 칸
function Processes({ list }: { list: IncidentProcess[] }) {
  return (
    <section className="panel table-card processes">
      <div className="card-title"><h2>Target processes</h2></div>
      <table>
        <thead>
          <tr>
            <th>PID</th>
            <th>PPID</th>
            <th>Process</th>
            <th>User</th>
            <th>Command line</th>
            <th>Connections</th>
            <th>Killed</th>
          </tr>
        </thead>
        <tbody>
          {list.map((p) => (
            <tr key={p.pid}>
              <td className="mono">{p.pid}</td>
              <td className="mono muted">{p.ppid ?? "-"}</td>
              <td className="proc" title={p.exe}>
                {p.process ?? "-"}
                {p.exe_deleted && <span className="tag">deleted exe</span>}
              </td>
              <td>{p.user ?? "-"}</td>
              <td className="mono cmd" title={p.cmdline}>{p.cmdline || "-"}</td>
              <td className="mono">{p.connections.join(", ") || "-"}</td>
              <td>{p.killed === null ? "-" : p.killed ? "Yes" : "No"}</td>
            </tr>
          ))}
        </tbody>
      </table>
      <p className="list-end">
        {list.length === 0 ? "No process information." : ""}
      </p>
    </section>
  );
}

function Timeline({ incident }: { incident: Incident }) {
  const [opened, setOpened] = useState<Set<number>>(() => new Set());
  return (
    <section className="panel table-card">
      <div className="card-title"><h2>Timeline</h2></div>
      <table>
        <EventHead />
        <tbody>
          {incident.timeline.map((ev) => (
            <EventRow key={ev.id} ev={ev} fresh={false} withDate withMs
                      incidentLink={false}
                      open={opened.has(ev.id)}
                      onToggle={() => setOpened((s) => toggleId(s, ev.id))} />
          ))}
        </tbody>
      </table>
      <p className="list-end">
        {incident.timeline.length === 0 ? "No related events." : ""}
      </p>
    </section>
  );
}
