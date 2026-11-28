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

  const fields: [string, ReactNode][] = [
    ["exe", item.exe],
    ["comm", item.comm !== item.process && item.comm],
    ["cmdline", item.cmdline],
    ["parent", item.parent && <Chain parent={item.parent} />],
    ["cwd", item.cwd],
    ["local", item.local],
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
