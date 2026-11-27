import { useState } from "react";
import { Button } from "@/components/common/Button";
import { ApiError, api } from "@/lib/client";
import "./ReviewActions.scss";

type Phase = "idle" | "confirm" | "busy";
export type ReviewAction = "allow" | "block";

// Block은 프로세스 종료와 목적지 차단이 따르므로 한 번 더 확인
/**
 * compact면 안내 문구 없이 버튼만 표시
 * 확인 단계 진입, 종료는 onConfirm으로 전달 (토스트가 확인 문구 표시)
 */
export function ReviewActions({ connId, compact, onDecided, onConfirm }: {
  connId: number;
  compact?: boolean;
  onDecided?: (action: ReviewAction) => void;
  onConfirm?: (confirming: boolean) => void;
}) {
  const [phase, setPhaseState] = useState<Phase>("idle");
  const setPhase = (next: Phase) => {
    setPhaseState(next);
    onConfirm?.(next === "confirm");
  };
  const [error, setError] = useState("");
  const size = compact ? "sm" : undefined;

  const decide = async (action: ReviewAction) => {
    setPhase("busy");
    setError("");
    try {
      await api.post("/api/review", { id: String(connId), action });
      onDecided?.(action);
    } catch (e) {
      setError(e instanceof ApiError ? e.message : "Request failed");
    }
    setPhase("idle");
  };

  return (
    <div className={compact ? "review-actions compact" : "review-actions"}>
      {phase === "confirm" ? (
        <>
          {!compact && (
            <span className="prompt">
              Kill the process and block this destination?
            </span>
          )}
          <Button size={size} onClick={() => setPhase("idle")}>
            Cancel
          </Button>
          <Button variant="danger-solid" size={size}
                  onClick={() => decide("block")}>
            Block
          </Button>
        </>
      ) : (
        <>
          {!compact && (
            <span className="prompt">Waiting for your decision</span>
          )}
          <Button size={size} disabled={phase === "busy"}
                  onClick={() => decide("allow")}>
            Allow
          </Button>
          <Button variant="danger" size={size} disabled={phase === "busy"}
                  onClick={() => setPhase("confirm")}>
            Block
          </Button>
        </>
      )}
      {error && <span className="error">{error}</span>}
    </div>
  );
}
