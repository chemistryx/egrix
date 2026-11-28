import { useEffect } from "react";
import { Link, NavLink, Outlet } from "react-router";
import { Button } from "@/components/common/Button";
import { Icon } from "@/components/common/Icon";
import { Logo } from "@/components/common/Logo";
import { Toast, notifyReview } from "@/components/notifications/Toast";
import { usePopover } from "@/hooks/popover";
import { formatUptime } from "@/lib/format";
import {
  reconnect, startLive, subscribeEvents, useLive,
} from "@/stores/live";
import "./AppLayout.scss";

const TABS = [
  ["/", "Dashboard"],
  ["/connections", "Connections"],
  ["/events", "Events"],
] as const;

export function AppLayout() {
  const connected = useLive((s) => s.connected);

  useEffect(() => {
    startLive();
    return subscribeEvents(notifyReview);
  }, []);

  return (
    <div className={connected ? undefined : "disconnected"}>
      <header className="topbar">
        <Link to="/" className="brand"><Logo height={24} /></Link>
        <nav>
          {TABS.map(([to, label]) => (
            <NavLink key={to} to={to} end>{label}</NavLink>
          ))}
        </nav>
        <Account />
      </header>
      {!connected && (
        <div className="banner" role="alert">
          <Icon name="alert" />
          Connection lost. Reconnecting...
          <Button size="sm" onClick={reconnect}>Reconnect</Button>
        </div>
      )}
      <Outlet />
      <Footer />
      <Toast />
    </div>
  );
}

function Account() {
  const user = useLive((s) => s.user);
  const menu = usePopover<HTMLDivElement>();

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
            <span>Signed in as</span>
            <strong>{user}</strong>
          </div>
          <form method="post" action="/api/logout">
            <button type="submit">Sign out</button>
          </form>
        </div>
      )}
    </div>
  );
}

function Footer() {
  const status = useLive((s) => s.status);
  return (
    <footer className="pagefoot">
      <span className="pagefoot-brand">
        <Logo height={18} muted />
        {status && `v${status.version}`}
      </span>
      <span>{status && `Uptime ${formatUptime(status.uptime_sec)}`}</span>
    </footer>
  );
}
