import { cloneElement, useEffect, useLayoutEffect, useRef, useState,
         type FocusEvent, type HTMLAttributes, type MouseEvent,
         type ReactElement, type ReactNode } from "react";
import { createPortal } from "react-dom";
import "./Tooltip.scss";

const SHOW_DELAY_MS = 300;
const GAP = 6; // 대상 요소와 툴팁 사이 간격 (px)
const MARGIN = 8; // 화면 가장자리와의 최소 간격 (px)

interface Anchor {
  rect: DOMRect;
  below: boolean; // 대상 요소 아래에 표시하면 true
}

type Trigger = MouseEvent<HTMLElement> | FocusEvent<HTMLElement>;

export function Tooltip({ text, children }: {
  text: ReactNode;
  children: ReactElement<HTMLAttributes<HTMLElement>>;
}) {
  const [anchor, setAnchor] = useState<Anchor | null>(null);
  const timer = useRef(0);
  const tip = useRef<HTMLDivElement>(null);

  const show = (e: Trigger) => {
    const rect = e.currentTarget.getBoundingClientRect();
    window.clearTimeout(timer.current);
    timer.current = window.setTimeout(() => {
      setAnchor({ rect, below: rect.top < 40 });
    }, SHOW_DELAY_MS);
  };
  const hide = () => {
    window.clearTimeout(timer.current);
    setAnchor(null);
  };

  useEffect(() => () => window.clearTimeout(timer.current), []);

  // 스크롤하면 숨김
  useEffect(() => {
    if (anchor === null)
      return;
    window.addEventListener("scroll", hide, true);
    return () => window.removeEventListener("scroll", hide, true);
  }, [anchor]);

  // 툴팁 크기를 잰 뒤 대상 요소 가운데에 맞추고 화면 안으로 제한
  useLayoutEffect(() => {
    const el = tip.current;
    if (anchor === null || el === null)
      return;
    const { rect, below } = anchor;
    const width = el.offsetWidth;
    const maxLeft = window.innerWidth - width - MARGIN;
    const left = Math.min(Math.max(rect.left + rect.width / 2 - width / 2,
                                   MARGIN), maxLeft);
    const top = below ? rect.bottom + GAP
                      : rect.top - el.offsetHeight - GAP;
    el.style.left = `${left}px`;
    el.style.top = `${top}px`;
    el.style.visibility = "visible";
  }, [anchor]);

  if (text === "" || text === null || text === undefined)
    return children;

  const trigger = cloneElement(children, {
    onMouseEnter: show,
    onMouseLeave: hide,
    onFocus: show,
    onBlur: hide,
  });
  return (
    <>
      {trigger}
      {anchor && createPortal(
        <div className="tooltip" role="tooltip" ref={tip}>{text}</div>,
        document.body,
      )}
    </>
  );
}
