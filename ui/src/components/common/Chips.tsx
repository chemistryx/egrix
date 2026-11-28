import "./Chips.scss";

export interface ChipOption<T> {
  value: T;
  label: string;
  count?: number;
}

interface ChipsProps<T> {
  ariaLabel: string;
  options: ChipOption<T>[];
  value: T;
  onSelect: (value: T) => void;
}

export function Chips<T extends string>({ ariaLabel, options, value,
                                          onSelect }: ChipsProps<T>) {
  return (
    <div className="chips" role="group" aria-label={ariaLabel}>
      {options.map((o) => (
        <button key={o.value} type="button" aria-pressed={o.value === value}
                className={o.value === value ? "active" : undefined}
                onClick={() => onSelect(o.value)}>
          {o.label}
          {o.count !== undefined && <span>{o.count}</span>}
        </button>
      ))}
    </div>
  );
}
