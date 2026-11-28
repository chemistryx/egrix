import { useNavigate } from "react-router";
import { Severity } from "@/components/incidents/Severity";
import { useLang, useTranslation } from "@/i18n";
import { eventTime } from "@/lib/format";
import { summaryTitle } from "@/lib/incidents";
import { useLive } from "@/stores/live";
import "./Incidents.scss";

export function Incidents() {
  const incidents = useLive((s) => s.incidents);
  const navigate = useNavigate();
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const list = Object.values(incidents ?? {}).sort((a, b) => b.id - a.id);

  let empty = "";
  if (incidents === null)
    empty = t("common.loading");
  else if (list.length === 0)
    empty = t("incident.none");

  return (
    <main>
      <title>{`${t("nav.incidents")} | egrix`}</title>
      <section className="panel table-card incidents-table">
        <table>
          <thead>
            <tr>
              <th>{t("field.time")}</th>
              <th>{t("field.severity")}</th>
              <th>{t("incident.type")}</th>
              <th>{t("field.process")}</th>
              <th>{t("field.pid")}</th>
              <th>{t("field.destination")}</th>
              <th>{t("field.blockedBy")}</th>
              <th>{t("field.response")}</th>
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
                <td className="title">{summaryTitle(item, lang, t)}</td>
                <td className="proc">{item.process}</td>
                <td className="mono muted">{item.pid}</td>
                <td className="mono">{item.remote}</td>
                <td>{item.source}</td>
                <td className="muted">
                  {t("incident.listKilled",
                     { killed: item.killed, total: item.victims })}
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
