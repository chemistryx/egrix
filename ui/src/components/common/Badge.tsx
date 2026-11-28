import { isMessageKey, useTranslation } from "@/i18n";
import type { EventTag } from "@/types/api";
import "./Badge.scss";

export function Badge({ tag }: { tag: EventTag }) {
  const t = useTranslation();
  const name = tag.toLowerCase();
  const key = `tag.${name}`;
  return (
    <span className={`badge v-${name}`}>
      {isMessageKey(key) ? t(key) : tag}
    </span>
  );
}
