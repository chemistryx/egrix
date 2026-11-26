// 모든 화면 공통 헤더(<egrix-header active="...">)와 푸터(<egrix-footer>)

import { getJson } from "./common.js";

const SVG_NS = "http://www.w3.org/2000/svg";

const TABS = [
  ["dashboard", "Dashboard", "/"],
  ["connections", "Connections", "/connections.html"],
  ["events", "Events", "/events.html"],
];

// 태그, 속성, 자식(문자열은 텍스트)으로 요소 생성
function el(tag, attrs, ...children) {
  const node = document.createElement(tag);
  for (const [name, value] of Object.entries(attrs))
    node.setAttribute(name, value);
  node.append(...children);
  return node;
}

// 선 아이콘, paths는 SVG path d 목록
function icon(paths, size) {
  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("width", size);
  svg.setAttribute("height", size);
  svg.setAttribute("viewBox", "0 0 24 24");
  svg.setAttribute("fill", "none");
  svg.setAttribute("stroke", "currentColor");
  svg.setAttribute("stroke-width", "2");
  svg.setAttribute("stroke-linecap", "round");
  svg.setAttribute("aria-hidden", "true");
  for (const d of paths) {
    const path = document.createElementNS(SVG_NS, "path");
    path.setAttribute("d", d);
    svg.appendChild(path);
  }
  return svg;
}

/**
 * 헤더: 이름, 탭, 계정 메뉴(로그인한 경우만), 연결이 끊겼을 때 배너
 * 스트림 쪽(common.js connectStream)이 setConnected와 onReconnect 사용
 */
class EgrixHeader extends HTMLElement {
  connectedCallback() {
    const active = this.getAttribute("active");
    const nav = el("nav", {});
    for (const [key, label, href] of TABS) {
      const link = el("a", { href }, label);
      if (key === active)
        link.className = "active";
      nav.appendChild(link);
    }

    this.account = this.buildAccount();
    this.banner = this.buildBanner();
    this.onReconnect = null;

    const bar = el("header", { class: "topbar" },
                   el("span", { class: "brand" }, "egrix"), nav,
                   this.account);
    this.append(bar, this.banner);
    this.loadSession();
  }

  // 아이디 버튼과 드롭다운 (Signed in as, Sign out)
  buildAccount() {
    this.user = el("span", {});
    this.menuUser = el("strong", {});
    const button = el("button", {
      type: "button", class: "account-button", "aria-haspopup": "true",
      "aria-expanded": "false",
    }, this.user, icon(["M6 9l6 6 6-6"], 14));

    const signOut = el("form", { method: "post", action: "/api/logout" },
                       el("button", { type: "submit" }, "Sign out"));
    const menu = el("div", { class: "account-menu", hidden: "" },
                    el("div", { class: "who" },
                       el("span", {}, "Signed in as"), this.menuUser),
                    signOut);

    button.addEventListener("click", (e) => {
      e.stopPropagation();
      this.setMenuOpen(menu.hidden);
    });
    // 메뉴 밖을 누르거나 Esc를 누르면 닫기
    document.addEventListener("click", (e) => {
      if (!menu.contains(e.target))
        this.setMenuOpen(false);
    });
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape")
        this.setMenuOpen(false);
    });

    this.menu = menu;
    this.menuButton = button;
    return el("div", { class: "account", hidden: "" }, button, menu);
  }

  setMenuOpen(open) {
    this.menu.hidden = !open;
    this.menuButton.setAttribute("aria-expanded", String(open));
  }

  buildBanner() {
    const reconnect = el("button", { type: "button" }, "Reconnect");
    reconnect.addEventListener("click", () => {
      if (this.onReconnect)
        this.onReconnect();
    });
    return el("div", { class: "banner", role: "alert", hidden: "" },
              icon(["M12 3l10 18H2z", "M12 10v5", "M12 18h.01"], 18),
              "Connection lost. Reconnecting...", reconnect);
  }

  // 로그인을 켠 경우에만 계정 메뉴 표시
  async loadSession() {
    try {
      const body = await getJson("/api/session");
      if (body.data.user === null)
        return;
      this.user.textContent = body.data.user;
      this.menuUser.textContent = body.data.user;
      this.account.hidden = false;
    } catch (err) {
      // 계정 메뉴 숨김 유지
    }
  }

  // 끊기면 배너를 띄우고 본문을 흐리게, 다시 연결되면 원래대로
  setConnected(connected) {
    this.banner.hidden = connected;
    document.body.classList.toggle("disconnected", !connected);
  }
}

// 초 -> "17 minutes", "3 hours 12 minutes", "2 days 3 hours"
function formatUptime(sec) {
  const units = [
    ["day", Math.floor(sec / 86400)],
    ["hour", Math.floor(sec % 86400 / 3600)],
    ["minute", Math.floor(sec % 3600 / 60)],
  ];
  const first = units.findIndex(([, n]) => n > 0);
  if (first < 0)
    return "under a minute";

  return units.slice(first, first + 2)
    .filter(([, n]) => n > 0)
    .map(([unit, n]) => `${n} ${unit}${n === 1 ? "" : "s"}`)
    .join(" ");
}

// 푸터: 저작권, 가동 시간 (스트림의 status를 받을 때 setUptime으로 갱신)
class EgrixFooter extends HTMLElement {
  connectedCallback() {
    this.uptime = el("span", {});
    this.append(el("footer", { class: "pagefoot" },
                   el("span", {}, "© 2026 egrix"), this.uptime));
  }

  setUptime(sec) {
    this.uptime.textContent = `Uptime ${formatUptime(sec)}`;
  }
}

customElements.define("egrix-header", EgrixHeader);
customElements.define("egrix-footer", EgrixFooter);
