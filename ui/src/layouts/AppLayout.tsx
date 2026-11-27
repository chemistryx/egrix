import { useEffect, useState } from "react";
import { NavLink, Outlet } from "react-router";
import { Button } from "@/components/common/Button";
import { Icon } from "@/components/common/Icon";
import { useLiveState } from "@/hooks/live";
import { usePopover } from "@/hooks/popover";
import { api } from "@/lib/client";
import { formatUptime } from "@/lib/format";
import "./AppLayout.scss";

const TABS = [
  ["/", "Dashboard"],
  ["/connections", "Connections"],
  ["/events", "Events"],
] as const;

export function AppLayout() {
  const { connected, reconnect } = useLiveState();

  return (
    <div className={connected ? undefined : "disconnected"}>
      <header className="topbar">
        <span className="brand">egrix</span>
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
    </div>
  );
}

// 로그인을 켠 경우에만 계정 메뉴 표시
function Account() {
  const [user, setUser] = useState<string | null>(null);
  const menu = usePopover<HTMLDivElement>();

  useEffect(() => {
    api.get<{ user: string | null }>("/api/session")
      .then((session) => setUser(session.user))
      .catch(() => {});
  }, []);

  if (user === null)
    return null;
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
  const { status } = useLiveState();
  return (
    <footer className="pagefoot">
      <span>© 2026 egrix{status && ` v${status.version}`}</span>
      <span>{status && `Uptime ${formatUptime(status.uptime_sec)}`}</span>
    </footer>
  );
}
