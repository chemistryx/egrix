import { Fragment } from "react";
import "./CodeText.scss";

export function CodeText({ text }: { text: string }) {
  const parts = text.split(/`([^`\n]+)`/);
  return (
    <>
      {parts.map((part, i) => (i % 2 === 1
        ? <code key={i} className="code-text">{part}</code>
        : <Fragment key={i}>{part}</Fragment>))}
    </>
  );
}
