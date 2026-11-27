import { useCallback, useRef, useState } from "react";
import type { Connection, ConnectionChange } from "@/types/api";

const FRESH_MS = 1800; // 새 연결 강조 시간 (CSS tr.fresh 애니메이션 길이)

/**
 * 스트림의 connections 메시지로 유지하는 현재 연결 목록
 * 처음 동기화처럼 연달아 오는 변경은 다음 화면 갱신 때 한 번에 그림
 * 처음 그린 뒤에 생긴 연결만 새 연결로 강조 (재접속 후 다시 받은 연결은 제외)
 */
export function useConnectionStore() {
  const state = useRef({
    connections: new Map<number, Connection>(),
    seen: new Set<number>(),
    freshUntil: new Map<number, number>(),
    primed: false,
    frame: 0,
  });
  const [list, setList] = useState<Connection[]>([]);

  const renderSoon = useCallback(() => {
    const s = state.current;
    if (s.frame !== 0)
      return;
    s.frame = requestAnimationFrame(() => {
      s.frame = 0;
      s.primed = true;
      setList([...s.connections.values()]);
    });
  }, []);

  const apply = useCallback((change: ConnectionChange) => {
    const s = state.current;
    if (change.type === "removed") {
      s.connections.delete(change.id);
    } else {
      const { id } = change.conn;
      if (!s.seen.has(id) && s.primed)
        s.freshUntil.set(id, Date.now() + FRESH_MS);
      s.seen.add(id);
      s.connections.set(id, change.conn);
    }
    renderSoon();
  }, [renderSoon]);

  // 스트림이 (다시) 열리면 전체를 새로 받으므로 비움
  const clear = useCallback(() => {
    state.current.connections.clear();
    renderSoon();
  }, [renderSoon]);

  const isFresh = useCallback((id: number) => {
    return (state.current.freshUntil.get(id) ?? 0) > Date.now();
  }, []);

  return { list, apply, clear, isFresh };
}
