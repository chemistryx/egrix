import "./Logo.scss";

interface LogoProps {
  height?: number;
  muted?: boolean;
}

export function Logo({ height = 24, muted = false }: LogoProps) {
  return (
    <svg className={muted ? "logo logo-muted" : "logo"} viewBox="0 0 176 84"
         height={height} role="img" aria-label="egrix">
      <path transform="translate(3 0)"
            d="M39.34 44 A19.75 19.75 0 1 0 35.13 52.7 L28.62 47.23 A11.25 11.25 0 1 1 30.51 44 Z" />
      <rect x="8" y="36" width="29" height="8" />
      <g className="logo-stroke">
        <circle cx="66" cy="40" r="14.5" />
        <path d="M80.5 21 V62 A11 11 0 0 1 69.5 73 H55" />
        <path d="M97.5 60 V21" />
        <path d="M128.5 21 V60" />
      </g>
      <path d="M97.5 24.84 H102 A21.15 21.15 0 0 1 114.15 21 H118 V30 H113 C107.3 30 102.3 33.7 102 40 H97.5 Z" />
      <circle cx="128.5" cy="11" r="5" />
      <polygon points="139,21 150,21 175,60 164,60" />
      <polygon className="logo-accent" points="139,60 150,60 175,21 164,21" />
    </svg>
  );
}
