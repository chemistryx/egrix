import { useState } from "react";
import { Button } from "@/components/common/Button";
import { ApiError, api } from "@/lib/client";
import "./ReviewActions.scss";

type Phase = "idle" | "confirm" | "busy";

// Block은 프로세스 종료와 목적지 차단이 따르므로 한 번 더 확인
export function ReviewActions({ connId, compact }: {
  connId: number;
  compact?: boolean;
}) {
  const [phase, setPhase] = useState<Phase>("idle");
  const [error, setError] = useState("");
  const size = compact ? "sm" : undefined;

  const decide = async (action: "allow" | "block") => {
    setPhase("busy");
    setError("");
    try {
      await api.post("/api/review", { id: String(connId), action });
    } catch (e) {
      setError(e instanceof ApiError ? e.message : "Request failed");
    }
    setPhase("idle");
  };

  return (
    <div className={compact ? "review-actions compact" : "review-actions"}>
      {phase === "confirm" ? (
        <>
          <span className="prompt">
            Kill the process and block this destination?
          </span>
          <Button variant="danger-solid" size={size}
                  onClick={() => decide("block")}>
            Block
          </Button>
          <Button size={size} onClick={() => setPhase("idle")}>
            Cancel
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
