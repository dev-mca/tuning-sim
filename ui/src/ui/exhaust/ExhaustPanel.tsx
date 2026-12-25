import {
  CATALYSTS,
  isSameExhaustSystem,
  MAX_PRIMARY_LENGTH_M,
  MIN_PRIMARY_LENGTH_M,
  OPEN_EXHAUST_SYSTEM,
  REAR_MUFFLERS,
  STOCK_EXHAUST_SYSTEM,
} from '../../domain/exhaust.ts';
import type {
  CatalystType,
  ExhaustSettings,
  ExhaustSettingsPayload,
  RearMufflerType,
} from '../../protocol/messages.ts';
import { useSnapshot, useStore } from '../../state/StoreContext.ts';
import { Button } from '../controls/Button.tsx';
import { SettingSlider } from '../controls/SettingSlider.tsx';
import { Panel } from '../layout/Panel.tsx';

const CM_PER_M = 100;
const LENGTH_STEP_CM = 5;
const UNKNOWN: ExhaustSettingsPayload = {
  primaryLength_m: MIN_PRIMARY_LENGTH_M,
  stockPrimaryLength_m: MIN_PRIMARY_LENGTH_M,
  pulseModel: 'classic',
  affectsTorque: true,
  ...STOCK_EXHAUST_SYSTEM,
};

const CATALYST_LABELS: Record<CatalystType, string> = {
  stock: 'stock',
  sport: 'sport (200 cells)',
  none: 'none (straight pipe)',
};
const MUFFLER_LABELS: Record<RearMufflerType, string> = {
  chamber: 'chambers (quiet)',
  absorption: 'absorption (stock)',
  straight: 'straight pipe',
};

/** The exhaust from the header to the tailpipe (research.md §2.8a, §6.4a, §7.5, §7.6a). */
export function ExhaustPanel() {
  const store = useStore();
  const { exhaust } = useSnapshot();
  const disabled = exhaust === null;
  const { stockPrimaryLength_m, affectsTorque, ...settings } = exhaust ?? UNKNOWN;
  const { primaryLength_m, pulseModel, catalyst, frontSilencer, rearMuffler } = settings;
  const isStock =
    primaryLength_m === stockPrimaryLength_m && isSameExhaustSystem(settings, STOCK_EXHAUST_SYSTEM);
  const change = (next: Partial<ExhaustSettings>): void => {
    store.setExhaust({ ...settings, ...next });
  };
  const stock_cm = (stockPrimaryLength_m * CM_PER_M).toFixed(0);

  return (
    <Panel
      title="Exhaust system"
      subtitle={
        affectsTorque
          ? 'Pressure waves in the primaries help or hinder the gas exchange, depending on speed'
          : 'The turbine damps the pressure waves: the length changes the sound, not the torque'
      }
      actions={
        <div className="flex gap-1.5">
          <Button
            disabled={disabled || isStock}
            onClick={() => {
              change({ primaryLength_m: stockPrimaryLength_m, ...STOCK_EXHAUST_SYSTEM });
            }}
            title={`Fit all original parts again (header ${stock_cm} cm)`}
          >
            Stock
          </Button>
          <Button
            variant="primary"
            disabled={disabled}
            onClick={() => {
              change(OPEN_EXHAUST_SYSTEM);
            }}
            title="No catalyst, no silencers: loud, a little more power"
          >
            Open
          </Button>
        </div>
      }
    >
      <SettingSlider
        label="Primary length"
        unit="cm"
        value={primaryLength_m * CM_PER_M}
        min={MIN_PRIMARY_LENGTH_M * CM_PER_M}
        max={MAX_PRIMARY_LENGTH_M * CM_PER_M}
        step={LENGTH_STEP_CM}
        disabled={disabled}
        title="Longer pipes move the torque gain to lower speeds. The ECU does not know the new header: check lambda and correct the VE table"
        onChange={(length_cm) => {
          change({ primaryLength_m: length_cm / CM_PER_M });
        }}
      />
      <div className="flex flex-wrap items-center gap-x-6 gap-y-2 text-sm">
        <PartSelect
          label="Catalyst"
          value={catalyst}
          options={CATALYSTS}
          labels={CATALYST_LABELS}
          disabled={disabled}
          onChange={(value) => {
            change({ catalyst: value });
          }}
        />
        <PartSelect
          label="Rear muffler"
          value={rearMuffler}
          options={REAR_MUFFLERS}
          labels={MUFFLER_LABELS}
          disabled={disabled}
          onChange={(value) => {
            change({ rearMuffler: value });
          }}
        />
        <label
          className="flex cursor-pointer items-center gap-2"
          title="Extra silencer in the middle of the car"
        >
          <input
            type="checkbox"
            checked={frontSilencer}
            disabled={disabled}
            onChange={(event) => {
              change({ frontSilencer: event.target.checked });
            }}
            className="size-4 accent-accent"
          />
          Front silencer
        </label>
      </div>
      <label
        className="flex cursor-pointer items-center gap-2 text-sm"
        title="Shape of the exhaust pulses from the computed gas flow of the cylinder instead of a synthetic pulse"
      >
        <input
          type="checkbox"
          checked={pulseModel === 'gasDynamics'}
          disabled={disabled}
          onChange={(event) => {
            change({ pulseModel: event.target.checked ? 'gasDynamics' : 'classic' });
          }}
          className="size-4 accent-accent"
        />
        Sound from computed gas flow
      </label>
    </Panel>
  );
}

function PartSelect<T extends string>({
  label,
  value,
  options,
  labels,
  disabled,
  onChange,
}: {
  label: string;
  value: T;
  options: readonly T[];
  labels: Record<T, string>;
  disabled: boolean;
  onChange: (value: T) => void;
}) {
  return (
    <label className="flex items-center gap-2 text-muted">
      {label}
      <select
        value={value}
        disabled={disabled}
        onChange={(event) => {
          const next = options.find((option) => option === event.target.value);
          if (next !== undefined) {
            onChange(next);
          }
        }}
        className="rounded border border-line bg-canvas px-2 py-1 text-ink"
      >
        {options.map((option) => (
          <option key={option} value={option}>
            {labels[option]}
          </option>
        ))}
      </select>
    </label>
  );
}
