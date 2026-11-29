import { useEffect, useState, type ReactNode } from "react";
import { Link, useNavigate, useParams } from "react-router";
import { Button } from "@/components/common/Button";
import { CodeText } from "@/components/common/CodeText";
import { FieldLabel } from "@/components/common/FieldLabel";
import { Icon } from "@/components/common/Icon";
import { Pill, PillList } from "@/components/common/Pill";
import { Tooltip } from "@/components/common/Tooltip";
import { EventHead, EventRow } from "@/components/events/EventRow";
import { Severity } from "@/components/incidents/Severity";
import { notifyMessage } from "@/components/notifications/Toast";
import { toggleId } from "@/components/table/ExpandableRow";
import { Chain } from "@/components/table/DetailRow";
import { ApiError, api } from "@/lib/client";
import { localized, useLang, useTranslation, type MessageKey } from "@/i18n";
import { eventTime } from "@/lib/format";
import { categoryLabel, reportTitle } from "@/lib/incidents";
import { useLive } from "@/stores/live";
import type { Incident, IncidentProcess } from "@/types/api";
import "./IncidentReport.scss";

export function IncidentReport() {
  const id = Number(useParams().id);
  // 목록의 분석 상태가 바뀌면(분석 완료) 다시 조회
  const state = useLive((s) => s.incidents?.[id]?.analysis_state);
  const [incident, setIncident] = useState<Incident | null>(null);
  const [error, setError] = useState<MessageKey | "">("");
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const navigate = useNavigate();

  // 없는 보고서면 목록으로 이동, 그 외 실패는 이 페이지에 표시
  useEffect(() => {
    api.get<Incident>("/api/incidents", { params: { id } })
      .then((data) => {
        setIncident(data);
        setError("");
      })
      .catch((e) => {
        if (e instanceof ApiError && e.status === 404) {
          notifyMessage(t("incident.notFound"));
          navigate("/incidents", { replace: true });
          return;
        }
        setError("common.requestFailed");
      });
  }, [id, state]);

  if (incident === null) {
    return (
      <main>
        <BackLink />
        <p className="list-end">{t(error || "common.loading")}</p>
      </main>
    );
  }

  return (
    <main className="report">
      <title>{`${reportTitle(incident, lang, t)} | egrix`}</title>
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
  const t = useTranslation();
  return (
    <Link className="back" to="/incidents">
      <Icon name="arrow-left" />
      {t("incident.back")}
    </Link>
  );
}

function Header({ incident }: { incident: Incident }) {
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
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
          {reportTitle(incident, lang, t)}
          <span className="report-id">#{incident.id}</span>
        </h1>
        <dl className="report-meta">
          {incident.analysis_state !== "none" && (
            <>
              <dt>{t("field.severity")}</dt>
              <dd>
                <Severity severity={incident.analysis?.severity ?? null}
                          state={incident.analysis_state} />
              </dd>
            </>
          )}
          <dt>{t("field.process")}</dt>
          <dd>{incident.process} ({incident.pid})</dd>
          <dt>{t("field.destination")}</dt>
          <dd className="mono">{incident.remote}</dd>
          <dt>{t("incident.recorded")}</dt>
          <dd>{eventTime(incident.time, true)}</dd>
        </dl>
      </div>
      <Button onClick={download}>{t("incident.download")}</Button>
    </div>
  );
}

function Analysis({ incident }: { incident: Incident }) {
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const a = incident.analysis;
  let body: ReactNode;
  if (a !== null) {
    const actions = lang === "ko" && a.actions_ko.length > 0
      ? a.actions_ko : a.actions_en;
    body = (
      <>
        <p><CodeText text={localized(lang, a.summary_en, a.summary_ko)} /></p>
        <h4>{t("incident.impact")}</h4>
        <p><CodeText text={localized(lang, a.impact_en, a.impact_ko)} /></p>
        {a.mitre.length > 0 && (
          <>
            <h4>{t("incident.mitre")}</h4>
            <PillList>
              {a.mitre.map((id) => <Pill key={id} className="mono">{id}</Pill>)}
            </PillList>
          </>
        )}
        <h4>{t("incident.checks")}</h4>
        <ol>
          {actions.map((x, i) => <li key={i}><CodeText text={x} /></li>)}
        </ol>
      </>
    );
  } else {
    const key = ({
      none: "incident.analysisNone",
      pending: "incident.analysisPending",
      failed: "incident.analysisFailed",
      done: null,
    } as const)[incident.analysis_state];
    body = <p className="muted">{key ? t(key) : ""}</p>;
  }

  return (
    <section className="panel analysis">
      <h2>{t("incident.analysis")}</h2>
      {body}
    </section>
  );
}

function Fields({ rows }: { rows: [MessageKey, ReactNode][] }) {
  return (
    <dl className="fields">
      {rows.filter(([, v]) => v !== "" && v !== null && v !== undefined)
           .map(([label, v]) => (
             <div key={label} className="field">
               <dt><FieldLabel label={label} /></dt>
               <dd>{v}</dd>
             </div>
           ))}
    </dl>
  );
}

function Overview({ incident }: { incident: Incident }) {
  const t = useTranslation();
  return (
    <section className="panel">
      <h2>{t("incident.connection")}</h2>
      <Fields rows={[
        ["field.process", `${incident.process} (${incident.pid})`],
        ["field.user", incident.user],
        ["field.exe", <span className="mono">{incident.exe}</span>],
        ["field.parent",
         incident.parent && <Chain parent={incident.parent} />],
        ["field.cwd", <span className="mono">{incident.cwd}</span>],
        ["field.source", <span className="mono">{incident.local}</span>],
        ["field.destination",
         <span className="mono">{incident.remote}</span>],
      ]} />
    </section>
  );
}

function Judgement({ incident }: { incident: Incident }) {
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const j = incident.judgement;
  return (
    <section className="panel">
      <h2>{t("incident.judgement")}</h2>
      <p className="judgement-reason">
        <CodeText text={localized(lang, j.reason, j.reason_ko)} />
      </p>
      <Fields rows={[
        ["field.judgedBy", j.source],
        ["field.confidence", j.confidence.toFixed(2)],
        ["field.category", categoryLabel(j.category, t)],
      ]} />
    </section>
  );
}

function Response({ incident }: { incident: Incident }) {
  const t = useTranslation();
  const r = incident.response;
  return (
    <section className="panel">
      <h2>{t("incident.response")}</h2>
      <Fields rows={[
        ["incident.mode",
         t(r.monitor ? "layout.monitorOnly" : "incident.enforcing")],
        ["field.killed", t("incident.killedOf",
                           { killed: r.killed, total: r.victims })],
        ["incident.nft", r.nft === null ? "-"
          : <span className="mono">
              {r.nft.ok ? r.nft.target
                        : t("incident.nftFailed", { target: r.nft.target })}
            </span>],
        ["incident.expires",
         r.nft?.ok ? eventTime(r.nft.expires, true) : ""],
        ["incident.blocklisted",
         t(r.blocklisted ? "incident.yes" : "incident.no")],
      ]} />
    </section>
  );
}

// 종료 대상 프로세스: 연결을 가진 프로세스와 자손
function Processes({ list }: { list: IncidentProcess[] }) {
  const t = useTranslation();
  return (
    <section className="panel table-card processes">
      <div className="card-title"><h2>{t("incident.targets")}</h2></div>
      <table>
        <thead>
          <tr>
            <th>{t("field.pid")}</th>
            <th>{t("field.ppid")}</th>
            <th>{t("field.process")}</th>
            <th>{t("field.user")}</th>
            <th>{t("field.cmdline")}</th>
            <th>{t("field.connections")}</th>
            <th>{t("field.killed")}</th>
          </tr>
        </thead>
        <tbody>
          {list.map((p) => (
            <tr key={p.pid}>
              <td className="mono">{p.pid}</td>
              <td className="mono muted">{p.ppid ?? "-"}</td>
              <Tooltip text={p.exe}>
                <td className="proc">
                  {p.process ?? "-"}
                  {p.exe_deleted && (
                    <Tooltip text={t("incident.exeDeletedHint")}>
                      <Pill tone="subtle">{t("incident.exeDeleted")}</Pill>
                    </Tooltip>
                  )}
                </td>
              </Tooltip>
              <td>{p.user ?? "-"}</td>
              <Tooltip text={p.cmdline}>
                <td className="mono cmd">{p.cmdline || "-"}</td>
              </Tooltip>
              <td className="mono">{p.connections.join(", ") || "-"}</td>
              <td>
                {p.killed === null ? "-"
                  : t(p.killed ? "incident.yes" : "incident.no")}
              </td>
            </tr>
          ))}
        </tbody>
      </table>
      <p className="list-end">
        {list.length === 0 ? t("incident.noProcesses") : ""}
      </p>
    </section>
  );
}

function Timeline({ incident }: { incident: Incident }) {
  const [opened, setOpened] = useState<Set<number>>(() => new Set());
  const t = useTranslation();
  return (
    <section className="panel table-card">
      <div className="card-title"><h2>{t("incident.timeline")}</h2></div>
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
        {incident.timeline.length === 0 ? t("incident.noEvents") : ""}
      </p>
    </section>
  );
}
