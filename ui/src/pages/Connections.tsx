import { useEffect, useState } from "react";
import { useSearchParams } from "react-router";
import { Chips } from "@/components/common/Chips";
import { Icon } from "@/components/common/Icon";
import { ConnectionTable } from "@/components/connections/ConnectionTable";
import { notifyMessage } from "@/components/notifications/Toast";
import { useNow } from "@/hooks/now";
import { useTranslation, type MessageKey } from "@/i18n";
import { sortConnections } from "@/lib/connections";
import { useLive } from "@/stores/live";
import type { Connection, Verdict } from "@/types/api";

const AGE_REFRESH_MS = 30000; // 연결 시간을 다시 그리는 간격

const CHIPS: [Verdict | "", MessageKey][] = [
  ["", "common.all"],
  ["REVIEW", "tag.review"],
  ["PENDING", "tag.pending"],
  ["ALLOW", "tag.allow"],
];

function matches(conn: Connection, query: string): boolean {
  const text = `${conn.process} ${conn.user} ${conn.remote} ${conn.exe}`;
  return text.toLowerCase().includes(query);
}

export function Connections() {
  const connections = useLive((s) => s.connections);
  const fresh = useLive((s) => s.fresh);
  const synced = useLive((s) => s.synced);
  const now = useNow(AGE_REFRESH_MS);
  const [verdict, setVerdict] = useState<Verdict | "">("");
  const [search, setSearch] = useState("");
  const t = useTranslation();
  const [params, setParams] = useSearchParams();
  const openParam = params.get("open");

  // 펼칠 연결이 이미 닫혔으면 안내 후 주소에서 제거
  useEffect(() => {
    if (!synced || openParam === null || openParam in connections)
      return;
    notifyMessage(t("connections.closed"));
    setParams({}, { replace: true });
  }, [synced, openParam]);

  const list = Object.values(connections);
  const query = search.trim().toLowerCase();
  const shown = sortConnections(list).filter((c) => {
    if (verdict && c.verdict !== verdict)
      return false;
    return query === "" || matches(c, query);
  });

  let empty = t("common.loading");
  if (synced)
    empty = list.length === 0 ? t("connections.none")
                              : t("connections.noMatch");

  return (
    <main>
      <title>{`${t("nav.connections")} | egrix`}</title>
      <div className="toolbar">
        <Chips ariaLabel={t("field.verdict")} value={verdict} onSelect={setVerdict}
               options={CHIPS.map(([v, label]) => ({
                 value: v,
                 label: t(label),
                 count: v ? list.filter((c) => c.verdict === v).length
                          : list.length,
               }))} />

        <label className="filter-input search">
          <Icon name="search" />
          <input id="search" autoComplete="off" spellCheck={false}
                 aria-label={t("connections.searchLabel")}
                 placeholder={t("connections.search")}
                 value={search} onChange={(e) => setSearch(e.target.value)} />
        </label>
      </div>

      <section className="panel table-card">
        <ConnectionTable connections={shown} withUser fresh={fresh} now={now}
                         empty={empty}
                         initialOpen={openParam ? Number(openParam)
                                                : undefined} />
      </section>
    </main>
  );
}
