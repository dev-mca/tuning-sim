import { MAX_PRIMARY_LENGTH_M, MIN_PRIMARY_LENGTH_M } from '../../domain/exhaust.ts';
import type { ExhaustSettingsPayload } from '../../protocol/messages.ts';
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
};

/** Exhaust header length and the pulse model of the sound (research.md §7.5, §7.6a). */
export function ExhaustPanel() {
  const store = useStore();
  const { exhaust } = useSnapshot();
  const disabled = exhaust === null;
  const { primaryLength_m, stockPrimaryLength_m, pulseModel, affectsTorque } = exhaust ?? UNKNOWN;
  const stock_cm = (stockPrimaryLength_m * CM_PER_M).toFixed(0);

  return (
    <Panel
      title="Exhaust header"
      subtitle={
        affectsTorque
          ? 'Pressure waves in the primaries help or hinder the gas exchange, depending on speed'
          : 'The turbine damps the pressure waves: the length changes the sound, not the torque'
      }
      actions={
        <Button
          disabled={disabled || primaryLength_m === stockPrimaryLength_m}
          onClick={() => {
            store.setExhaust({ primaryLength_m: stockPrimaryLength_m, pulseModel });
          }}
          title={`Fit the original header again (${stock_cm} cm)`}
        >
          Stock header
        </Button>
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
          store.setExhaust({ primaryLength_m: length_cm / CM_PER_M, pulseModel });
        }}
      />
      <label
        className="flex cursor-pointer items-center gap-2 text-sm"
        title="Shape of the exhaust pulses from the computed gas flow of the cylinder instead of a synthetic pulse"
      >
        <input
          type="checkbox"
          checked={pulseModel === 'gasDynamics'}
          disabled={disabled}
          onChange={(event) => {
            store.setExhaust({
              primaryLength_m,
              pulseModel: event.target.checked ? 'gasDynamics' : 'classic',
            });
          }}
          className="size-4 accent-accent"
        />
        Sound from computed gas flow
      </label>
    </Panel>
  );
}
