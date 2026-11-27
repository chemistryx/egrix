import type { EventTag } from "@/types/api";
import "./Badge.scss";

export function Badge({ tag }: { tag: EventTag }) {
  return <span className={`badge v-${tag.toLowerCase()}`}>{tag}</span>;
}
