import type { HTMLAttributes } from "react";
import { classes } from "@/lib/classes";
import "./Pill.scss";

type Tone = "outline" | "subtle" | "review";

export function Pill({ tone = "outline", className, ...rest }:
  HTMLAttributes<HTMLSpanElement> & { tone?: Tone }) {
  return <span className={classes("pill", `pill-${tone}`, className)}
               {...rest} />;
}

export function PillList(props: HTMLAttributes<HTMLDivElement>) {
  return <div {...props} className={classes("pill-list", props.className)} />;
}
