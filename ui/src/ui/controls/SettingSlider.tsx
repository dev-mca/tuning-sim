interface SettingSliderProps {
  label: string;
  unit: string;
  value: number;
  min?: number;
  max: number;
  step?: number;
  /** Decimals of the number next to the slider. */
  decimals?: number;
  disabled?: boolean;
  title?: string;
  onChange: (value: number) => void;
}

/** Labelled slider with its value, used by all ECU settings panels. */
export function SettingSlider({
  label,
  unit,
  value,
  min = 0,
  max,
  step = 1,
  decimals = 0,
  disabled = false,
  title,
  onChange,
}: SettingSliderProps) {
  return (
    <label
      title={title}
      className={`flex items-center gap-3 text-sm ${disabled ? 'opacity-40' : ''}`}
    >
      <span className="w-44 shrink-0 text-muted">{label}</span>
      <input
        type="range"
        min={min}
        max={max}
        step={step}
        value={value}
        disabled={disabled}
        onChange={(event) => {
          onChange(Number(event.target.value));
        }}
        className="h-1.5 min-w-0 flex-1 cursor-pointer accent-accent disabled:cursor-not-allowed"
      />
      <span className="w-28 text-right whitespace-nowrap font-mono text-ink tabular-nums">
        {value.toFixed(decimals)} {unit}
      </span>
    </label>
  );
}
