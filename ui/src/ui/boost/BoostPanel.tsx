import { useRef } from 'react';

import type { BlowOffType, BoostSettings } from '../../protocol/messages.ts';
import { useSnapshot, useStore } from '../../state/StoreContext.ts';
import { Button } from '../controls/Button.tsx';
import { SettingSlider } from '../controls/SettingSlider.tsx';
import { type GaugeZone, RadialGauge } from '../gauges/RadialGauge.tsx';
import { Panel } from '../layout/Panel.tsx';
import { useAnimationFrame } from '../useAnimationFrame.ts';

const KPA_PER_BAR = 100;
const RPM_PER_KRPM = 1000;

/** Same defaults as simcore's BoostSettings (core/src/domain/ecu/ecu.hpp). */
const STOCK: BoostSettings = {
  closedLoop: true,
  kp_pct_per_kPa: 0.4,
  ki_pct_per_kPa_s: 0.8,
  kd_pct_s_per_kPa: 0.02,
  overboostCut_kPaAbs: 260,
  blowOff: 'atmospheric',
};
/** Far too much integral gain: boost overshoots and swings around the target. */
const NERVOUS = { closedLoop: true, kp_pct_per_kPa: 1, ki_pct_per_kPa_s: 30, kd_pct_s_per_kPa: 0 };

const BLOW_OFF_OPTIONS: readonly { value: BlowOffType; label: string; title: string }[] = [
  { value: 'atmospheric', label: 'Atmospheric', title: 'Vents into the open: loud "pshh"' },
  { value: 'recirculating', label: 'Recirculating', title: 'Back into the intake: quiet, stock' },
  { value: 'none', label: 'None', title: 'Air flows back through the wheel: compressor surge' },
];

const SPEED_ZONES: readonly GaugeZone[] = [
  { from: 180, to: 200, tone: 'warn' },
  { from: 200, to: 220, tone: 'danger' },
];
const RETARD_ZONES: readonly GaugeZone[] = [
  { from: 1, to: 5, tone: 'warn' },
  { from: 5, to: 12, tone: 'danger' },
];

/** Turbo gauges, boost controller (PID + wastegate) and blow-off valve (research.md §3.3, §5.4). */
export function BoostPanel() {
  const store = useStore();
  const { boost, hello } = useSnapshot();
  const targetRef = useRef<HTMLSpanElement>(null);
  const dutyRef = useRef<HTMLSpanElement>(null);
  const blowOffRef = useRef<HTMLSpanElement>(null);
  const surgeRef = useRef<HTMLSpanElement>(null);

  useAnimationFrame(() => {
    const state = store.latestState();
    if (targetRef.current !== null) {
      const target = state?.boostTarget_kPa ?? null;
      targetRef.current.textContent =
        target === null ? '—' : `${(target / KPA_PER_BAR).toFixed(2)} bar`;
    }
    if (dutyRef.current !== null) {
      const duty = state?.wastegateDuty_pct ?? null;
      dutyRef.current.textContent = duty === null ? '—' : `${duty.toFixed(0)} %`;
    }
    if (blowOffRef.current !== null) {
      blowOffRef.current.dataset.active = state?.blowOff === true ? 'true' : 'false';
    }
    if (surgeRef.current !== null) {
      surgeRef.current.dataset.active = state?.surge === true ? 'true' : 'false';
    }
  });

  if (hello?.engine.charging !== 'turbo') {
    return null; // naturally aspirated: nothing to control
  }
  const settings = boost ?? STOCK;
  const disabled = boost === null;
  const change = (next: Partial<BoostSettings>): void => {
    store.setBoost({ ...settings, ...next });
  };

  return (
    <Panel
      title="Boost"
      subtitle="Wastegate duty = table + PID; edit boostTarget and wastegateDuty above"
      actions={
        <div className="flex gap-1.5">
          <Button
            disabled={disabled}
            onClick={() => {
              store.setBoost(STOCK);
            }}
            title="Stock controller and atmospheric blow-off valve"
          >
            Stock
          </Button>
          <Button
            disabled={disabled}
            onClick={() => {
              change(NERVOUS);
            }}
            title="Much too aggressive gains: watch the boost oscillate"
          >
            Nervous PID
          </Button>
        </div>
      }
    >
      <div className="grid grid-cols-3 gap-2">
        <RadialGauge
          label="Boost"
          unit="bar"
          min={-1}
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
          label="Turbo"
          unit="1000/min"
          min={0}
          max={220}
          majorStep={40}
          minorPerMajor={4}
          zones={SPEED_ZONES}
          read={(state) =>
            state.turboSpeed_rpm === undefined || state.turboSpeed_rpm === null
              ? null
              : state.turboSpeed_rpm / RPM_PER_KRPM
          }
          format={(value) => value.toFixed(0)}
        />
        <RadialGauge
          label="Knock retard"
          unit="°"
          min={0}
          max={12}
          majorStep={2}
          minorPerMajor={2}
          zones={RETARD_ZONES}
          read={(state) => state.knockRetard_deg ?? 0}
          format={(value) => value.toFixed(1)}
        />
      </div>
      <div className="flex flex-wrap items-center gap-x-5 gap-y-2 font-mono text-xs text-muted">
        <span>
          target <span ref={targetRef} className="text-sm text-ink tabular-nums" />
        </span>
        <span>
          wastegate duty <span ref={dutyRef} className="text-sm text-ink tabular-nums" />
        </span>
        <span
          ref={blowOffRef}
          className="rounded border border-line px-1.5 py-0.5 data-[active=true]:border-accent data-[active=true]:bg-accent data-[active=true]:text-canvas"
          title="Lit while the blow-off valve lets air out"
        >
          BLOW-OFF
        </span>
        <span
          ref={surgeRef}
          className="rounded border border-line px-1.5 py-0.5 data-[active=true]:border-redline data-[active=true]:bg-redline data-[active=true]:text-canvas"
          title="Lit while air flows backwards through the compressor"
        >
          SURGE
        </span>
      </div>
      <div className="flex flex-col gap-3">
        <label className="flex cursor-pointer items-center gap-2 text-sm">
          <input
            type="checkbox"
            checked={settings.closedLoop}
            disabled={disabled}
            onChange={(event) => {
              change({ closedLoop: event.target.checked });
            }}
            className="size-4 accent-accent"
          />
          Closed loop (PID corrects the duty table)
        </label>
        <SettingSlider
          label="P gain"
          unit="%/kPa"
          value={settings.kp_pct_per_kPa}
          max={5}
          step={0.1}
          decimals={1}
          disabled={disabled || !settings.closedLoop}
          title="Reacts to the current boost error"
          onChange={(kp_pct_per_kPa) => {
            change({ kp_pct_per_kPa });
          }}
        />
        <SettingSlider
          label="I gain"
          unit="%/kPa·s"
          value={settings.ki_pct_per_kPa_s}
          max={50}
          step={0.2}
          decimals={1}
          disabled={disabled || !settings.closedLoop}
          title="Removes the remaining error; too much makes the boost swing"
          onChange={(ki_pct_per_kPa_s) => {
            change({ ki_pct_per_kPa_s });
          }}
        />
        <SettingSlider
          label="D gain"
          unit="%·s/kPa"
          value={settings.kd_pct_s_per_kPa}
          max={0.2}
          step={0.01}
          decimals={2}
          disabled={disabled || !settings.closedLoop}
          title="Brakes fast boost changes, against overshoot"
          onChange={(kd_pct_s_per_kPa) => {
            change({ kd_pct_s_per_kPa });
          }}
        />
        <SettingSlider
          label="Overboost fuel cut"
          unit="kPa abs"
          value={settings.overboostCut_kPaAbs}
          min={110}
          max={350}
          step={5}
          disabled={disabled}
          onChange={(overboostCut_kPaAbs) => {
            change({ overboostCut_kPaAbs });
          }}
        />
        <div className="flex items-center gap-3 text-sm">
          <span className="w-44 shrink-0 text-muted">Blow-off valve</span>
          <div
            role="radiogroup"
            aria-label="Blow-off valve"
            className="flex flex-wrap rounded-md border border-line p-0.5 text-xs"
          >
            {BLOW_OFF_OPTIONS.map((option) => (
              <button
                key={option.value}
                type="button"
                role="radio"
                aria-checked={settings.blowOff === option.value}
                title={option.title}
                disabled={disabled}
                onClick={() => {
                  change({ blowOff: option.value });
                }}
                className="rounded px-2.5 py-1 font-semibold text-muted transition hover:text-ink aria-checked:bg-accent aria-checked:text-canvas"
              >
                {option.label}
              </button>
            ))}
          </div>
        </div>
      </div>
    </Panel>
  );
}
