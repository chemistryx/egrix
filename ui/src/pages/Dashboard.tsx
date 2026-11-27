import { useReducer, useState } from "react";
import { Link } from "react-router";
import { ActivityChart } from "@/components/charts/ActivityChart";
import { SparklineChart } from "@/components/charts/SparklineChart";
import { Badge } from "@/components/common/Badge";
import { ConnectionTable } from "@/components/connections/ConnectionTable";
import { ReviewActions } from "@/components/connections/ReviewActions";
import { useConnectionStore } from "@/hooks/connectionStore";
import { useLive } from "@/hooks/live";
import { useNow } from "@/hooks/now";
import { classes } from "@/lib/classes";
import { api, withQuery } from "@/lib/client";
import { sortConnections } from "@/lib/connections";
import { eventTime } from "@/lib/format";
import {
  INITIAL_STATS, series, statsReducer, statsWindow, sum,
} from "@/lib/stats";
import type {
  ConnectionChange, EgrixEvent, EventPage, Minute,
} from "@/types/api";
import "./Dashboard.scss";

const MAX_CONNECTIONS = 8;
const MAX_ATTENTION = 20;
const ATTENTION_FILTER = "tag == BLOCK || tag == REVIEW";
const AGE_REFRESH_MS = 30000; // Open for, 분 경계 다시 그리는 간격

const ATTENTION_LINK = withQuery("/events", { filter: ATTENTION_FILTER });

export function Dashboard() {
  const store = useConnectionStore();
  const now = useNow(AGE_REFRESH_MS);
  const [stats, dispatch] = useReducer(statsReducer, INITIAL_STATS);
  const [attention, setAttention] = useState<EgrixEvent[] | null>(null);
  const [synced, setSynced] = useState(false);

  useLive(async ({ signal, stream }) => {
    const page = await api.get<EventPage>("/api/events", {
      params: { limit: MAX_ATTENTION, filter: ATTENTION_FILTER }, signal,
    });
    const body = await api.get<{ minutes: Minute[] }>("/api/stats",
                                                      { signal });
    if (signal.aborted)
      return;

    setAttention(page.events);
    dispatch({ type: "load", minutes: body.minutes, loadedAt: Date.now() });

    // 재접속마다 연결 표 전체를 다시 받으므로 열릴 때 비움
    stream(withQuery("/api/stream", { since: page.last_id }), {
      connections: (change: ConnectionChange) => store.apply(change),
      events: (ev: EgrixEvent) => {
        dispatch({ type: "event", tag: ev.tag, time: ev.time });
        if (ev.tag === "BLOCK" || ev.tag === "REVIEW")
          setAttention((list) => [ev, ...(list ?? [])]
            .slice(0, MAX_ATTENTION));
      },
    }, () => {
      store.clear();
      setSynced(true);
    });
  }, []);

  const list = store.list;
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
      <title>egrix</title>
      <div className="cards">
        <Card title="Connections" period="now"
              value={synced ? list.length : "-"}
              values={liveSeries("conns", list.length)} />
        <Card title="Pending" period="now" value={synced ? pending : "-"}
              values={liveSeries("pending", pending)} />
        <Card title="Blocked" period="last 60m" variant="block"
              value={stats.loaded ? sum(minutes, "block") : "-"}
              values={series(minutes, "block")} />
        <Card title="Review" period="last 60m" variant="review"
              value={stats.loaded ? sum(minutes, "review") : "-"}
              values={series(minutes, "review")} />
      </div>

      <div className="row-split">
        <section className="activity">
          <div className="section-head">
            <h2>Activity</h2>
            <span className="sub">per minute, last 60m</span>
            <div className="legend">
              <span><i className="bar-allow" />allow</span>
              <span><i className="bar-review" />review</span>
              <span><i className="bar-block" />block</span>
            </div>
          </div>
          <ActivityChart minutes={minutes} />
        </section>

        <section className="table-card attention">
          <div className="card-title">
            <h2>Needs attention</h2>
            <Link className="more" to={ATTENTION_LINK}>Open in Events</Link>
          </div>
          <div className="attention-list">
            {(attention ?? []).map((ev) => (
              <AttentionItem key={ev.id} ev={ev}
                             reviewable={ev.tag === "REVIEW" &&
                                         reviewing.has(ev.conn_id)} />
            ))}
          </div>
          <p className="list-end">
            {attention === null ? "Loading..."
              : attention.length === 0 ? "Nothing to review." : ""}
          </p>
        </section>
      </div>

      <section className="table-card">
        <div className="card-title">
          <h2>Open connections</h2>
          <span className="count">{list.length}</span>
          <Link className="more" to="/connections">View all</Link>
        </div>
        <ConnectionTable
          connections={sortConnections(list).slice(0, MAX_CONNECTIONS)}
          withUser={false} isFresh={store.isFresh} now={now}
          empty={synced ? "No outbound connections." : "Loading..."} />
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

function AttentionItem({ ev, reviewable }: {
  ev: EgrixEvent;
  reviewable: boolean;
}) {
  const reason = ev.reason || ev.message;
  return (
    <div className="attention-item">
      <Badge tag={ev.tag} />
      <div className="body">
        <div className="line">
          <strong>{ev.process}</strong>
          <span className="mono muted">{ev.remote}</span>
          <span className="time">{eventTime(ev.time, false)}</span>
        </div>
        <div className="reason" title={reason}>{reason}</div>
        {reviewable && <ReviewActions connId={ev.conn_id} compact />}
      </div>
    </div>
  );
}
