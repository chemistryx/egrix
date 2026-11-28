import { useCallback, useEffect, useRef, useState } from "react";
import { useSearchParams } from "react-router";
import { Button } from "@/components/common/Button";
import { Icon } from "@/components/common/Icon";
import { EventRow } from "@/components/events/EventRow";
import { toggleId } from "@/components/table/ExpandableRow";
import { usePopover } from "@/hooks/popover";
import { classes } from "@/lib/classes";
import { ApiError, api, withQuery } from "@/lib/client";
import { parseMessage, subscribeAfter, useLive } from "@/stores/live";
import type { EgrixEvent, EventPage } from "@/types/api";
import "./Events.scss";

const PAGE_SIZE = 100;
const VALIDATE_DELAY_MS = 300;

const PRESETS: [string, string][] = [
  ["All", ""],
  ["Block", "tag == BLOCK"],
  ["Review", "tag == REVIEW"],
  ["Allow", "tag == ALLOW"],
  ["Pending", "tag == PENDING"],
  ["Action", "tag == ACTION"],
  ["Error", "tag == ERROR"],
];

interface Row {
  ev: EgrixEvent;
  fresh: boolean;
}

type FilterState = "" | "valid" | "invalid";

export function Events() {
  const [params, setParams] = useSearchParams();
  const epoch = useLive((s) => s.epoch);
  const filter = params.get("filter") ?? "";

  const [input, setInput] = useState(filter);
  const [filterState, setFilterState] = useState<FilterState>("");
  const [filterError, setFilterError] = useState("");
  const [rows, setRows] = useState<Row[]>([]);
  const [opened, setOpened] = useState<Set<number>>(() => new Set());
  const [hasMore, setHasMore] = useState(false);
  const [loading, setLoading] = useState(false);
  const [loaded, setLoaded] = useState(false);
  const [blocked, setBlocked] = useState(false); // 필터 문법 오류로 조회 불가

  const generation = useRef(0); // 이전 조회의 늦은 응답 무시용
  const loadingOlder = useRef(false);
  const validateSeq = useRef(0); // 늦게 도착한 검사 결과 무시용
  const listEnd = useRef<HTMLParagraphElement>(null);
  const syntax = usePopover<HTMLFormElement>();

  /**
   * 필터에 맞는 최신 페이지를 불러온 뒤 그 이후 이벤트를 실시간 수신
   * 필터가 없으면 앱 전체 스트림, 있으면 서버에서 거른 필터 스트림 사용
   * 앱 전체 스트림이 다시 열리면(epoch) 처음부터 다시 조회
   */
  useEffect(() => {
    if (epoch === 0)
      return;
    const controller = new AbortController();
    let source: EventSource | null = null;
    const add = (ev: EgrixEvent) => {
      setRows((list) => [{ ev, fresh: true }, ...list]);
    };

    // 반환값은 페이지의 마지막 이벤트 id, 실패하면 예외
    const loadPage = async () => {
      generation.current++;
      let page: EventPage;
      try {
        page = await api.get<EventPage>("/api/events", {
          params: { limit: PAGE_SIZE, filter }, signal: controller.signal,
        });
      } catch (e) {
        if (e instanceof ApiError && !controller.signal.aborted)
          showInvalid(e.message);
        throw e;
      }
      if (controller.signal.aborted)
        throw new Error("aborted");

      setOpened(new Set());
      setLoaded(true);
      setBlocked(false);
      setRows(page.events.map((ev) => ({ ev, fresh: false })));
      setHasMore(page.has_more);
      return page.last_id;
    };

    if (filter === "") {
      const unsubscribe = subscribeAfter(loadPage, add);
      return () => {
        controller.abort();
        unsubscribe();
      };
    }

    loadPage()
      .then((lastId) => {
        source = new EventSource(
          withQuery("/api/stream", { since: lastId, filter }));
        source.addEventListener("events", (msg) => {
          add(parseMessage<EgrixEvent>(msg));
        });
      })
      .catch(() => {});
    return () => {
      controller.abort();
      source?.close();
    };
  }, [filter, epoch]);

  // 필터 문법 오류로 조회할 수 없는 상태 표시
  const showInvalid = (message: string) => {
    setOpened(new Set());
    setLoaded(true);
    setFilterState("invalid");
    setFilterError(message);
    setRows([]);
    setHasMore(false);
    setBlocked(true);
  };

  const loadOlder = useCallback(async () => {
    if (loadingOlder.current || !hasMore || rows.length === 0)
      return;
    loadingOlder.current = true;
    const gen = generation.current;
    const oldest = rows[rows.length - 1].ev.id;
    setLoading(true);
    try {
      const page = await api.get<EventPage>("/api/events", {
        params: { before: oldest, limit: PAGE_SIZE, filter },
      });
      if (gen === generation.current) {
        const older = page.events.filter((ev) => ev.id < oldest)
          .map((ev) => ({ ev, fresh: false }));
        setRows((list) => [...list, ...older]);
        setHasMore(page.has_more);
      }
    } catch {
      // 다시 스크롤하면 재시도
    }
    loadingOlder.current = false;
    setLoading(false);
  }, [hasMore, rows, filter]);

  /**
   * 표 끝이 화면에 들어오면 이전 기록 이어 붙이기
   * observe 직후에도 한 번 호출되므로 스크롤이 없는 짧은 페이지도 처리
   */
  useEffect(() => {
    const end = listEnd.current;
    if (end === null)
      return;
    const observer = new IntersectionObserver((entries) => {
      if (entries[0].isIntersecting)
        loadOlder();
    });
    observer.observe(end);
    return () => observer.disconnect();
  }, [loadOlder]);

  /**
   * 서버에 한 건만 조회해 필터 문법 검사
   * 반환값: 적용 가능하면 true
   */
  const validate = async (text: string): Promise<boolean> => {
    const seq = ++validateSeq.current;
    if (text.trim() === "") {
      setFilterState("");
      setFilterError("");
      return true;
    }
    let error = "";
    try {
      await api.get("/api/events", { params: { limit: 1, filter: text } });
    } catch (e) {
      if (!(e instanceof ApiError))
        return false;
      error = e.message;
    }
    if (seq !== validateSeq.current)
      return false; // 그 사이 입력이 바뀜
    setFilterState(error === "" ? "valid" : "invalid");
    setFilterError(error);
    return error === "";
  };

  // 입력이 멈추면 문법 검사, 처음에는 주소로 들어온 필터 검사
  useEffect(() => {
    const timer = window.setTimeout(() => validate(input), VALIDATE_DELAY_MS);
    return () => window.clearTimeout(timer);
  }, [input]);

  const applyFilter = async (text: string) => {
    if (!await validate(text))
      return;
    const next = text.trim();
    setParams(next ? { filter: next } : {}, { replace: true });
  };

  let endText = "";
  if (!loaded || loading)
    endText = "Loading...";
  else if (blocked)
    endText = "Fix the filter to see events.";
  else if (rows.length === 0)
    endText = filter ? "No matching events." : "No events yet.";

  return (
    <main>
      <title>Events | egrix</title>
      <div className="toolbar">
        <div className="chips" role="group" aria-label="Preset filters">
          {PRESETS.map(([label, preset]) => (
            <button key={label} type="button"
                    className={preset === filter ? "active" : undefined}
                    onClick={() => {
                      setInput(preset);
                      applyFilter(preset);
                    }}>
              {label}
            </button>
          ))}
        </div>

        <form className="filter-form" ref={syntax.ref}
              onSubmit={(e) => {
                e.preventDefault();
                applyFilter(input);
              }}>
          <label className={classes("filter-input", filterState)}>
            <Icon name="filter" />
            <input id="filter" className="mono" autoComplete="off"
                   spellCheck={false} aria-label="Filter expression"
                   placeholder="Filter, e.g. tag == BLOCK && dport == 4444"
                   value={input} onChange={(e) => setInput(e.target.value)} />
          </label>
          <Button type="submit" variant="primary">Apply</Button>
          <Button variant="ghost" iconOnly aria-label="Filter syntax"
                  aria-expanded={syntax.open} onClick={syntax.toggle}>
            <Icon name="help" />
          </Button>
          {syntax.open && <SyntaxHelp />}
        </form>
      </div>
      {filterError && <p className="filter-error">{filterError}</p>}

      <section className="panel table-card">
        <table>
          <thead>
            <tr>
              <th>Time</th>
              <th>Event</th>
              <th>Process</th>
              <th>PID</th>
              <th>Destination</th>
              <th>Category</th>
              <th>Message</th>
            </tr>
          </thead>
          <tbody>
            {rows.map(({ ev, fresh }) => (
              <EventRow key={ev.id} ev={ev} fresh={fresh} withDate
                        open={opened.has(ev.id)}
                        onToggle={() => setOpened((s) => toggleId(s, ev.id))} />
            ))}
          </tbody>
        </table>
        <p className="list-end" ref={listEnd}>{endText}</p>
      </section>
    </main>
  );
}

function SyntaxHelp() {
  const fields = ["tag", "proc", "pid", "user", "exe", "cmd", "src", "dst",
                  "sport", "dport", "category", "source", "conf", "msg"];
  const operators = ["==", "!=", "contains", "<", "<=", ">", ">=", "&&",
                     "||", "!", "and", "or", "not", "( )"];
  const examples = [
    "dst == 10.0.0.0/8 && dport == 4444",
    "proc contains curl and not user == root",
    "conf < 0.7 && source == llm",
  ];
  return (
    <div className="popover syntax">
      <h3>Fields</h3>
      <div className="tokens">
        {fields.map((f) => <code key={f}>{f}</code>)}
      </div>
      <h3>Operators</h3>
      <div className="tokens">
        {operators.map((op) => <code key={op}>{op}</code>)}
      </div>
      <h3>Examples</h3>
      <ul className="examples">
        {examples.map((ex) => <li key={ex}><code>{ex}</code></li>)}
        <li><code>curl</code> <span>A bare word searches all text</span></li>
      </ul>
    </div>
  );
}
