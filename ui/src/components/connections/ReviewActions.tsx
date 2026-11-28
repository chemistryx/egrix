import { useState } from "react";
import { Button } from "@/components/common/Button";
import { useTranslation } from "@/i18n";
import { ApiError, api } from "@/lib/client";
import "./ReviewActions.scss";

type Phase = "idle" | "confirm" | "busy";
export type ReviewAction = "allow" | "block";

export function ReviewActions({ connId, compact, onDecided, onConfirm }: {
  connId: number;
  compact?: boolean; // 안내 문구 없이 버튼만 표시
  onDecided?: (action: ReviewAction) => void;
  onConfirm?: (confirming: boolean) => void; // 차단 확인 단계 진입, 종료 알림
}) {
  const [phase, setPhaseState] = useState<Phase>("idle");
  const setPhase = (next: Phase) => {
    setPhaseState(next);
    onConfirm?.(next === "confirm");
  };
  const [error, setError] = useState("");
  const t = useTranslation();
  const size = compact ? "sm" : undefined;

  const decide = async (action: ReviewAction) => {
    setPhase("busy");
    setError("");
    try {
      await api.post("/api/review", { id: String(connId), action });
      onDecided?.(action);
    } catch (e) {
      setError(e instanceof ApiError ? e.message : t("common.requestFailed"));
    }
    setPhase("idle");
  };

  return (
    <div className={compact ? "review-actions compact" : "review-actions"}>
      {phase === "confirm" ? (
        <>
          {!compact && (
            <span className="prompt">
              {t("review.confirm")}
            </span>
          )}
          <Button size={size} onClick={() => setPhase("idle")}>
            {t("review.cancel")}
          </Button>
          <Button variant="danger-solid" size={size}
                  onClick={() => decide("block")}>
            {t("review.block")}
          </Button>
        </>
      ) : (
        <>
          {!compact && (
            <span className="prompt">{t("review.waiting")}</span>
          )}
          <Button size={size} disabled={phase === "busy"}
                  onClick={() => decide("allow")}>
            {t("review.allow")}
          </Button>
          <Button variant="danger" size={size} disabled={phase === "busy"}
                  onClick={() => setPhase("confirm")}>
            {t("review.block")}
          </Button>
        </>
      )}
      {error && <span className="error">{error}</span>}
    </div>
  );
}
