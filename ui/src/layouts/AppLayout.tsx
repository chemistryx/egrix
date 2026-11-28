import { useEffect } from "react";
import { Link, NavLink, Outlet } from "react-router";
import { Button } from "@/components/common/Button";
import { Icon } from "@/components/common/Icon";
import { Logo } from "@/components/common/Logo";
import { Pill } from "@/components/common/Pill";
import { Tooltip } from "@/components/common/Tooltip";
import {
  Toast, notifyIncident, notifyReview,
} from "@/components/notifications/Toast";
import { usePopover } from "@/hooks/popover";
import { useLang, useTranslation, type Lang, type MessageKey } from "@/i18n";
import { formatUptime } from "@/lib/format";
import {
  reconnect, startLive, subscribeEvents, subscribeIncidents, useLive,
} from "@/stores/live";
import "./AppLayout.scss";

const TABS: [string, MessageKey][] = [
  ["/", "nav.dashboard"],
  ["/connections", "nav.connections"],
  ["/events", "nav.events"],
  ["/incidents", "nav.incidents"],
];

// 언어 이름은 그 언어로 표시
const LANGUAGES: [Lang, string][] = [["en", "English"], ["ko", "한국어"]];

export function AppLayout() {
  const connected = useLive((s) => s.connected);
  const t = useTranslation();

  useEffect(() => {
    startLive();
    const unsubscribeEvents = subscribeEvents(notifyReview);
    const unsubscribeIncidents = subscribeIncidents(notifyIncident);
    return () => {
      unsubscribeEvents();
      unsubscribeIncidents();
    };
  }, []);

  return (
    <div className={connected ? undefined : "disconnected"}>
      <header className="topbar">
        <Link to="/" className="brand"><Logo height={24} /></Link>
        <nav>
          {TABS.map(([to, label]) => (
            <NavLink key={to} to={to} end={to === "/"}>{t(label)}</NavLink>
          ))}
        </nav>
        <MonitorBadge />
        <Account />
      </header>
      {!connected && (
        <div className="banner" role="alert">
          <Icon name="alert" />
          {t("layout.connectionLost")}
          <Button size="sm" onClick={reconnect}>{t("layout.reconnect")}</Button>
        </div>
      )}
      <Outlet />
      <Footer />
      <Toast />
    </div>
  );
}

// monitor 모드로 실행 중일 때만 표시 (차단이 실제로 일어나지 않음)
function MonitorBadge() {
  const monitor = useLive((s) => s.status?.mode === "monitor");
  const t = useTranslation();
  if (!monitor)
    return null;
  return (
    <Tooltip text={t("layout.monitorOnlyHint")}>
      <Pill tone="review" className="mode-badge">
        {t("layout.monitorOnly")}
      </Pill>
    </Tooltip>
  );
}

function Account() {
  const user = useLive((s) => s.user);
  const menu = usePopover<HTMLDivElement>();
  const { lang, setLang } = useLang();
  const t = useTranslation();

  if (user === null)
    return null; // 세션 확인 전
  return (
    <div className="account" ref={menu.ref}>
      <Button variant="ghost" className="account-button" aria-haspopup="true"
              aria-expanded={menu.open} onClick={menu.toggle}>
        <span>{user}</span>
        <Icon name="chevron" />
      </Button>
      {menu.open && (
        <div className="account-menu">
          <div className="who">
            <span>{t("layout.signedInAs")}</span>
            <strong>{user}</strong>
          </div>
          <div className="lang" role="group" aria-label={t("layout.language")}>
            {LANGUAGES.map(([code, name]) => (
              <button key={code} type="button"
                      className={code === lang ? "active" : undefined}
                      onClick={() => setLang(code)}>
                {name}
              </button>
            ))}
          </div>
          <form method="post" action="/api/logout">
            <button type="submit">{t("layout.signOut")}</button>
          </form>
        </div>
      )}
    </div>
  );
}

function Footer() {
  const status = useLive((s) => s.status);
  const t = useTranslation();
  return (
    <footer className="pagefoot">
      <span className="pagefoot-brand">
        <Logo height={18} muted />
        {status && `v${status.version}`}
      </span>
      <span>
        {status && t("layout.uptime",
                     { time: formatUptime(status.uptime_sec, t) })}
      </span>
    </footer>
  );
}
