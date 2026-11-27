/**
 * 실시간 스트림(/api/stream) 연결 상태 공유와 재접속
 * LiveProvider: 끊김 여부, 데몬 상태, Reconnect 동작을 화면 전체에 제공
 * useLive: 화면별 초기 조회와 스트림 연결, 실패하면 RETRY_MS 뒤 처음부터 다시 연결
 */

import {
  createContext, useContext, useEffect, useRef, useState,
  type DependencyList, type ReactNode,
} from "react";
import { api } from "@/lib/client";
import type { Status } from "@/types/api";

const RETRY_MS = 3000;

interface LiveState {
  connected: boolean;
  status: Status | null;
  setConnected: (connected: boolean) => void;
  setStatus: (status: Status) => void;
  reconnect: () => void;
  setReconnect: (handler: () => void) => void;
}

const LiveContext = createContext<LiveState | null>(null);

export function LiveProvider({ children }: { children: ReactNode }) {
  const [connected, setConnected] = useState(true);
  const [status, setStatus] = useState<Status | null>(null);
  const reconnectRef = useRef<() => void>(() => {});

  const [value] = useState<Omit<LiveState, "connected" | "status">>(() => ({
    setConnected,
    setStatus,
    reconnect: () => reconnectRef.current(),
    setReconnect: (handler) => { reconnectRef.current = handler; },
  }));

  return (
    <LiveContext.Provider value={{ ...value, connected, status }}>
      {children}
    </LiveContext.Provider>
  );
}

export function useLiveState(): LiveState {
  const live = useContext(LiveContext);
  if (live === null)
    throw new Error("useLiveState outside LiveProvider");
  return live;
}

// 스트림의 SSE 이벤트 이름별 처리 함수 (data는 JSON 해석 후 전달)
export type StreamHandlers = Record<string, (data: never) => void>;

export interface LiveSession {
  signal: AbortSignal; // 화면을 떠나거나 다시 시작하면 중단
  // 스트림 연결, onOpen은 (재)연결될 때마다 호출
  stream: (url: string, handlers: StreamHandlers, onOpen?: () => void)
    => void;
}

/**
 * start로 초기 데이터를 불러오고 스트림을 연결
 * deps가 바뀌거나 실패 후 재시도하면 이전 요청과 스트림을 닫고 start를 다시 호출
 * 잠시 끊기면 브라우저가 Last-Event-ID로 자동 재접속하고,
 * 재접속을 멈추면(데몬 재시작, 로그인 만료) 상태를 확인한 뒤 처음부터 다시 연결
 */
export function useLive(start: (session: LiveSession) => Promise<void>,
                        deps: DependencyList) {
  const live = useLiveState();
  const [attempt, setAttempt] = useState(0);

  useEffect(() => {
    const controller = new AbortController();
    const { signal } = controller;
    let source: EventSource | null = null;
    let timer = 0;

    const restart = () => {
      window.clearTimeout(timer);
      setAttempt((n) => n + 1);
    };
    const retryLater = () => {
      live.setConnected(false);
      timer = window.setTimeout(restart, RETRY_MS);
    };
    live.setReconnect(restart);

    const stream: LiveSession["stream"] = (url, handlers, onOpen) => {
      const es = new EventSource(url);
      source = es;
      es.addEventListener("open", () => {
        live.setConnected(true);
        onOpen?.();
      });
      es.addEventListener("status", (msg) => {
        live.setStatus(JSON.parse((msg as MessageEvent).data));
      });
      for (const [name, handle] of Object.entries(handlers)) {
        es.addEventListener(name, (msg) => {
          handle(JSON.parse((msg as MessageEvent).data) as never);
        });
      }
      es.onerror = async () => {
        live.setConnected(false);
        if (es.readyState !== EventSource.CLOSED)
          return;
        try {
          await api.get("/api/status", { signal }); // 401이면 로그인 화면으로
        } catch {
          // 데몬 응답 없음, 잠시 후 다시 연결
        }
        if (!signal.aborted)
          retryLater();
      };
    };

    start({ signal, stream }).catch(() => {
      if (!signal.aborted)
        retryLater();
    });

    return () => {
      controller.abort();
      source?.close();
      window.clearTimeout(timer);
    };
    // live의 함수들은 바뀌지 않음, deps와 재시도 횟수로만 다시 시작
  }, [...deps, attempt]);
}
