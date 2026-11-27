import type { ReactNode } from "react";
import { classes } from "@/lib/classes";
import { severityClass } from "@/lib/connections";
import type { EventTag } from "@/types/api";
import "./ExpandableRow.scss";

export function ExpandableRow({ tag, fresh, open, onToggle, cells, detail }: {
  tag: EventTag;
  fresh: boolean;
  open: boolean;
  onToggle: () => void;
  cells: ReactNode;
  detail: ReactNode;
}) {
  const className = classes("row", severityClass(tag), fresh && "fresh",
                            open && "open");
  return (
    <>
      <tr className={className} onClick={onToggle}>{cells}</tr>
      {open && detail}
    </>
  );
}

export function toggleId(set: Set<number>, id: number): Set<number> {
  const next = new Set(set);
  if (next.has(id))
    next.delete(id);
  else
    next.add(id);
  return next;
}
