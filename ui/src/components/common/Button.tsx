import type { ButtonHTMLAttributes } from "react";
import { classes } from "@/lib/classes";
import "./Button.scss";

type Variant = "primary" | "secondary" | "danger" | "danger-solid" | "ghost";

export function Button({
  variant = "secondary", size, iconOnly, className, type = "button", ...rest
}: ButtonHTMLAttributes<HTMLButtonElement> & {
  variant?: Variant;
  size?: "sm";
  iconOnly?: boolean; // 아이콘만 있는 정사각형 버튼, aria-label 필요
}) {
  return (
    <button type={type}
            className={classes("btn", `btn-${variant}`, size && `btn-${size}`,
                               iconOnly && "btn-icon", className)}
            {...rest} />
  );
}
