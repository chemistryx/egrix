import { useEffect, useReducer, useState } from "react";
import { Link } from "react-router";
import { ActivityChart } from "@/components/charts/ActivityChart";
import { SparklineChart } from "@/components/charts/SparklineChart";
import { Badge } from "@/components/common/Badge";
import { CodeText } from "@/components/common/CodeText";
import { Tooltip } from "@/components/common/Tooltip";
import { ConnectionTable } from "@/components/connections/ConnectionTable";
import { useNow } from "@/hooks/now";
import { localized, useLang, useTranslation } from "@/i18n";
import { classes } from "@/lib/classes";
import { api, withQuery } from "@/lib/client";
import { sortConnections } from "@/lib/connections";
import { eventTime } from "@/lib/format";
import {
  INITIAL_STATS, series, statsReducer, statsWindow, sum,
} from "@/lib/stats";
import { subscribeAfter, useLive } from "@/stores/live";
import type { EgrixEvent, EventPage, Minute } from "@/types/api";
import "./Dashboard.scss";

const MAX_CONNECTIONS = 8;
const MAX_ATTENTION = 20;
const ATTENTION_FILTER = "event == BLOCK || event == REVIEW";
const AGE_REFRESH_MS = 30000; // 연결 시간, 분 경계 다시 그리는 간격

const ATTENTION_LINK = withQuery("/events", { filter: ATTENTION_FILTER });

export function Dashboard() {
  const t = useTranslation();
  const connections = useLive((s) => s.connections);
  const fresh = useLive((s) => s.fresh);
  const synced = useLive((s) => s.synced);
  const epoch = useLive((s) => s.epoch);
  const now = useNow(AGE_REFRESH_MS);
  const [stats, dispatch] = useReducer(statsReducer, INITIAL_STATS);
  const [attention, setAttention] = useState<EgrixEvent[] | null>(null);

  /**
   * 스트림이 (다시) 열리면 확인 필요 목록과 통계를 새로 조회
   * 조회 중에 도착한 이벤트는 모아 두었다가 조회 결과 이후 것만 반영
   */
  useEffect(() => {
    if (epoch === 0)
      return;
    const controller = new AbortController();

    const load = async () => {
      const { signal } = controller;
      const [page, body] = await Promise.all([
        api.get<EventPage>("/api/events", {
          params: { limit: MAX_ATTENTION, filter: ATTENTION_FILTER }, signal,
        }),
        api.get<{ minutes: Minute[] }>("/api/stats", { signal }),
      ]);
      setAttention(page.events);
      dispatch({ type: "load", minutes: body.minutes, loadedAt: Date.now() });
      return page.last_id;
    };
    const unsubscribe = subscribeAfter(load, (ev) => {
      dispatch({ type: "event", tag: ev.tag, time: ev.time });
      if (ev.tag === "BLOCK" || ev.tag === "REVIEW")
        setAttention((list) => [ev, ...(list ?? [])].slice(0, MAX_ATTENTION));
    });

    return () => {
      controller.abort();
      unsubscribe();
    };
  }, [epoch]);

  const list = Object.values(connections);
  const pending = list.filter((c) => c.verdict === "PENDING").length;
  const minutes = statsWindow(stats, now);

  // 현재 분은 지금 열린 연결 기준
  const liveSeries = (key: "conns" | "pending", value: number) => {
    const values = series(minutes, key);
    if (synced && values.length > 0)
      values[values.length - 1] = value;
    return values;
  };

  const reviewing = new Set(list.filter((c) => c.verdict === "REVIEW")
                                .map((c) => c.id));

  return (
    <main>
      <title>{`${t("nav.dashboard")} | egrix`}</title>
      <div className="cards">
        <Card title={t("dashboard.connections")} period={t("dashboard.now")}
              value={synced ? list.length : "-"}
              values={liveSeries("conns", list.length)} />
        <Card title={t("tag.pending")} period={t("dashboard.now")}
              value={synced ? pending : "-"}
              values={liveSeries("pending", pending)} />
        <Card title={t("common.blocked")} period={t("dashboard.last60m")}
              variant="block"
              value={stats.loaded ? sum(minutes, "block") : "-"}
              values={series(minutes, "block")} />
        <Card title={t("tag.review")} period={t("dashboard.last60m")}
              variant="review"
              value={stats.loaded ? sum(minutes, "review") : "-"}
              values={series(minutes, "review")} />
      </div>

      <div className="row-split">
        <section className="panel activity">
          <div className="section-head">
            <h2>{t("dashboard.activity")}</h2>
            <span className="sub">{t("dashboard.activitySub")}</span>
            <div className="legend">
              <span><i className="bar-allow" />{t("tag.allow")}</span>
              <span><i className="bar-review" />{t("tag.review")}</span>
              <span><i className="bar-block" />{t("tag.block")}</span>
            </div>
          </div>
          <ActivityChart minutes={minutes} />
        </section>

        <section className="panel table-card attention">
          <div className="card-title">
            <h2>{t("dashboard.needsAttention")}</h2>
            <Link className="more" to={ATTENTION_LINK}>
              {t("dashboard.openInEvents")}
            </Link>
          </div>
          <div className="attention-list">
            {(attention ?? []).map((ev) => (
              <AttentionItem key={ev.id} ev={ev}
                             awaiting={ev.tag === "REVIEW" &&
                                       reviewing.has(ev.conn_id)} />
            ))}
          </div>
          <p className="list-end">
            {attention === null ? t("common.loading")
              : attention.length === 0 ? t("dashboard.nothingToReview") : ""}
          </p>
        </section>
      </div>

      <section className="panel table-card">
        <div className="card-title">
          <h2>{t("dashboard.openConnections")}</h2>
          <span className="count">{list.length}</span>
          <Link className="more" to="/connections">
            {t("dashboard.viewAll")}
          </Link>
        </div>
        <ConnectionTable
          connections={sortConnections(list).slice(0, MAX_CONNECTIONS)}
          withUser={false} fresh={fresh} now={now}
          empty={synced ? t("connections.none") : t("common.loading")} />
      </section>
    </main>
  );
}

function Card({ title, period, value, values, variant }: {
  title: string;
  period: string;
  value: number | "-"; // 불러오기 전에는 "-"
  values: number[];
  variant?: "block" | "review";
}) {
  return (
    <div className="card">
      <div className="card-head"><span>{title}</span><span>{period}</span></div>
      <div className={classes("value", variant)}>{value}</div>
      <SparklineChart values={values} variant={variant} />
    </div>
  );
}

function AttentionItem({ ev, awaiting }: {
  ev: EgrixEvent;
  awaiting: boolean;
}) {
  const lang = useLang((s) => s.lang);
  const t = useTranslation();
  const reason = localized(lang, ev.reason, ev.reason_ko) ||
                 localized(lang, ev.message, ev.message_ko);
  return (
    <div className="attention-item">
      <Badge tag={ev.tag} />
      <div className="body">
        <div className="line">
          <strong>{ev.process}</strong>
          <span className="mono muted">{ev.remote}</span>
          <span className="time">{eventTime(ev.time, false)}</span>
        </div>
        <Tooltip text={reason}>
          <div className="reason"><CodeText text={reason} /></div>
        </Tooltip>
        {awaiting && (
          <Link className="awaiting" to={`/connections?open=${ev.conn_id}`}>
            {t("dashboard.awaitingDecision")}
          </Link>
        )}
      </div>
    </div>
  );
}
