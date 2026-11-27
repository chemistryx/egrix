import { useState } from "react";
import { Icon } from "@/components/common/Icon";
import { ConnectionTable } from "@/components/connections/ConnectionTable";
import { useConnectionStore } from "@/hooks/connectionStore";
import { useLive } from "@/hooks/live";
import { useNow } from "@/hooks/now";
import { sortConnections } from "@/lib/connections";
import type { Connection, ConnectionChange, Verdict } from "@/types/api";

const AGE_REFRESH_MS = 30000; // Open for를 다시 그리는 간격

const CHIPS: [Verdict | "", string][] = [
  ["", "All"],
  ["BLOCK", "Block"],
  ["REVIEW", "Review"],
  ["PENDING", "Pending"],
  ["ALLOW", "Allow"],
];

function matches(conn: Connection, query: string): boolean {
  const text = `${conn.process} ${conn.user} ${conn.remote} ${conn.exe}`;
  return text.toLowerCase().includes(query);
}

export function Connections() {
  const store = useConnectionStore();
  const now = useNow(AGE_REFRESH_MS);
  const [verdict, setVerdict] = useState<Verdict | "">("");
  const [search, setSearch] = useState("");
  const [synced, setSynced] = useState(false);

  // 재접속마다 전체를 다시 받으므로 열릴 때 비움
  useLive(async ({ stream }) => {
    stream("/api/stream", {
      connections: (change: ConnectionChange) => store.apply(change),
    }, () => {
      store.clear();
      setSynced(true);
    });
  }, []);

  const list = store.list;
  const query = search.trim().toLowerCase();
  const shown = sortConnections(list).filter((c) => {
    if (verdict && c.verdict !== verdict)
      return false;
    return query === "" || matches(c, query);
  });

  let empty = "Loading...";
  if (synced)
    empty = list.length === 0 ? "No outbound connections."
                              : "No matching connections.";

  return (
    <main>
      <title>egrix - Connections</title>
      <div className="toolbar">
        <div className="chips" role="group" aria-label="Filter by verdict">
          {CHIPS.map(([v, label]) => (
            <button key={label} type="button"
                    className={v === verdict ? "active" : undefined}
                    onClick={() => setVerdict(v)}>
              {label}{" "}
              <span>{v ? list.filter((c) => c.verdict === v).length
                        : list.length}</span>
            </button>
          ))}
        </div>

        <label className="filter-input search">
          <Icon name="search" />
          <input id="search" autoComplete="off" spellCheck={false}
                 aria-label="Search connections"
                 placeholder="Search process, user, destination"
                 value={search} onChange={(e) => setSearch(e.target.value)} />
        </label>
      </div>

      <section className="table-card">
        <ConnectionTable connections={shown} withUser isFresh={store.isFresh}
                         now={now} empty={empty} />
      </section>
    </main>
  );
}
