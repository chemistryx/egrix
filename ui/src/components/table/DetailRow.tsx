import { Fragment, type ReactNode } from "react";
import { CodeText } from "@/components/common/CodeText";
import { FieldLabel } from "@/components/common/FieldLabel";
import { Icon } from "@/components/common/Icon";
import { localized, useLang, type MessageKey } from "@/i18n";
import type { Connection, EgrixEvent } from "@/types/api";
import "./DetailRow.scss";

export function DetailRow({ item, colSpan, actions }: {
  item: Connection | EgrixEvent;
  colSpan: number;
  actions?: ReactNode;
}) {
  const lang = useLang((s) => s.lang);
  const text = localized(lang, item.reason, item.reason_ko) ||
               ("message" in item
                  ? localized(lang, item.message, item.message_ko) : "");

  // 연결 표에 칸이 있는 user, judge, confidence는 이벤트에서만 표시
  const isEvent = "tag" in item;
  const llm = item.source?.startsWith("LLM") ?? false;
  const fields: [MessageKey, ReactNode][] = [
    ["field.user", isEvent && item.user],
    ["field.exe", item.exe],
    ["field.comm", item.comm !== item.process && item.comm],
    ["field.cmdline", item.cmdline],
    ["field.parent", item.parent && <Chain parent={item.parent} />],
    ["field.cwd", item.cwd],
    ["field.source", item.local],
    ["field.judgedBy", isEvent && item.source],
    ["field.confidence", isEvent && llm && item.confidence?.toFixed(2)],
  ];

  return (
    <tr className="detail">
      <td colSpan={colSpan}>
        {actions}
        <div className="why">
          {text && <p className="reason"><CodeText text={text} /></p>}
        </div>
        <dl>
          {fields.filter(([, value]) => value).map(([label, value]) => (
            <Fragment key={label}>
              <dt><FieldLabel label={label} /></dt>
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
