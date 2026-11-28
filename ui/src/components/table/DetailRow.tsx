import { Fragment, type ReactNode } from "react";
import { Icon } from "@/components/common/Icon";
import type { Connection, EgrixEvent } from "@/types/api";
import "./DetailRow.scss";

export function DetailRow({ item, colSpan, actions }: {
  item: Connection | EgrixEvent;
  colSpan: number;
  actions?: ReactNode;
}) {
  const text = item.reason || ("message" in item ? item.message : "");
  const signals = item.signals ?? [];

  // 연결 표에 칸이 있는 user, judge, confidence는 이벤트에서만 표시
  const isEvent = "tag" in item;
  const llm = item.source?.startsWith("LLM") ?? false;
  const fields: [string, ReactNode][] = [
    ["user", isEvent && item.user],
    ["exe", item.exe],
    ["comm", item.comm !== item.process && item.comm],
    ["cmdline", item.cmdline],
    ["parent", item.parent && <Chain parent={item.parent} />],
    ["cwd", item.cwd],
    ["source", item.local],
    ["judge", isEvent && item.source],
    ["confidence", isEvent && llm && item.confidence?.toFixed(2)],
  ];

  return (
    <tr className="detail">
      <td colSpan={colSpan}>
        {actions}
        <div className="why">
          {text && <p className="reason">{text}</p>}
          {signals.length > 0 && (
            <div className="signals">
              {signals.map((s, i) => (
                <span key={i} className="signal">{s}</span>
              ))}
            </div>
          )}
        </div>
        <dl>
          {fields.filter(([, value]) => value).map(([name, value]) => (
            <Fragment key={name}>
              <dt>{name}</dt>
              <dd>{value}</dd>
            </Fragment>
          ))}
        </dl>
      </td>
    </tr>
  );
}

export function Chain({ parent }: { parent: string }) {
  return (
    <span className="chain">
      {parent.split(" <- ").map((name, i) => (
        <span key={i}>
          {i > 0 && <Icon name="arrow-left" />}
          {name}
        </span>
      ))}
    </span>
  );
}
