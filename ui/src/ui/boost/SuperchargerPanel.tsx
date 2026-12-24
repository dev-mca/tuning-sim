import { useRef } from 'react';

import { MAX_BELT_RATIO, MIN_BELT_RATIO, superchargerName } from '../../domain/charging.ts';
import { useSnapshot, useStore } from '../../state/StoreContext.ts';
import { Button } from '../controls/Button.tsx';
import { SettingSlider } from '../controls/SettingSlider.tsx';
import { RadialGauge } from '../gauges/RadialGauge.tsx';
import { Panel } from '../layout/Panel.tsx';
import { useAnimationFrame } from '../useAnimationFrame.ts';

const KPA_PER_BAR = 100;
const RPM_PER_KRPM = 1000;
/** A bypass that is open at least this far counts as open. */
const BYPASS_OPEN_PCT = 5;
const PULLEY_STEP = 0.05;

/** Supercharger gauges and the pulley (research.md §5.5). */
export function SuperchargerPanel() {
  const store = useStore();
  const { supercharger, originalSupercharger, hello } = useSnapshot();
  const bypassRef = useRef<HTMLSpanElement>(null);

  useAnimationFrame(() => {
    if (bypassRef.current !== null) {
      const open = (store.latestState()?.bypass_pct ?? 0) > BYPASS_OPEN_PCT;
      bypassRef.current.dataset.active = open ? 'true' : 'false';
    }
  });

  const name = superchargerName(hello?.engine.charging);
  if (name === null) {
    return null;
  }
  const isWheel = hello?.engine.charging === 'centrifugal';
  const beltRatio = supercharger?.beltRatio ?? MIN_BELT_RATIO;
  const disabled = supercharger === null;

  return (
    <Panel
      title="Supercharger"
      subtitle={`${name}, driven by the crankshaft: no lag, but it costs engine power`}
      actions={
        <Button
          disabled={disabled || originalSupercharger === null}
          onClick={() => {
            if (originalSupercharger !== null) {
              store.setSupercharger(originalSupercharger);
            }
          }}
          title="Fit the original pulley again"
        >
          Stock pulley
        </Button>
      }
    >
      <div className="grid grid-cols-3 gap-2">
        <RadialGauge
          label="Boost"
          unit="bar"
          min={-0.5}
          max={1.5}
          majorStep={0.5}
          minorPerMajor={5}
          read={(state) =>
            state.boost_kPa === undefined || state.boost_kPa === null
              ? null
              : state.boost_kPa / KPA_PER_BAR
          }
          format={(value) => value.toFixed(2)}
          formatTick={(value) => value.toFixed(1)}
        />
        <RadialGauge
          label="Charger"
          unit="1000/min"
          min={0}
          max={isWheel ? 80 : 25}
          majorStep={isWheel ? 20 : 5}
          minorPerMajor={isWheel ? 4 : 5}
          read={(state) =>
            state.superchargerSpeed_rpm === undefined || state.superchargerSpeed_rpm === null
              ? null
              : state.superchargerSpeed_rpm / RPM_PER_KRPM
          }
          format={(value) => value.toFixed(1)}
        />
        <RadialGauge
          label="Drive power"
          unit="kW"
          min={0}
          max={80}
          majorStep={20}
          minorPerMajor={4}
          read={(state) => state.superchargerPower_kW ?? null}
          format={(value) => value.toFixed(0)}
        />
      </div>
      <div className="flex items-center font-mono text-xs text-muted">
        <span
          ref={bypassRef}
          className="rounded border border-line px-1.5 py-0.5 data-[active=true]:border-accent data-[active=true]:bg-accent data-[active=true]:text-canvas"
          title="Lit at part load: the bypass lets the charge air circulate, which saves drive power"
        >
          BYPASS OPEN
        </span>
      </div>
      <SettingSlider
        label="Pulley ratio"
        unit=": 1"
        value={beltRatio}
        min={MIN_BELT_RATIO}
        max={MAX_BELT_RATIO}
        step={PULLEY_STEP}
        decimals={2}
        disabled={disabled}
        title="A smaller pulley turns the charger faster: more boost, more drive power, hotter air"
        onChange={(ratio) => {
          store.setSupercharger({ beltRatio: ratio });
        }}
      />
    </Panel>
  );
}
