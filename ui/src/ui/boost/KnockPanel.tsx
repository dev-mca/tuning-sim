import { useRef } from 'react';

import type { KnockSettings } from '../../protocol/messages.ts';
import { useSnapshot, useStore } from '../../state/StoreContext.ts';
import { Panel } from '../layout/Panel.tsx';
import { useAnimationFrame } from '../useAnimationFrame.ts';

const FUELS: readonly { octane_RON: number; label: string }[] = [
  { octane_RON: 91, label: 'RON 91' },
  { octane_RON: 95, label: 'RON 95' },
  { octane_RON: 98, label: 'RON 98' },
  { octane_RON: 102, label: 'RON 102' },
  { octane_RON: 110, label: 'Race fuel 110' },
];
const DEFAULT: KnockSettings = { controlEnabled: true, octane_RON: 95 };

type KnockLevel = 'none' | 'light' | 'heavy';

function knockLevel(index: number): KnockLevel {
  if (index <= 0) {
    return 'none';
  }
  return index < 1 ? 'light' : 'heavy';
}

const LEVEL_TEXT: Record<KnockLevel, string> = {
  none: 'no knock',
  light: 'light knock',
  heavy: 'heavy knock',
};

/** Fuel and knock control (research.md §3.3, §4): how much ignition the engine tolerates. */
export function KnockPanel() {
  const store = useStore();
  const { knock } = useSnapshot();
  const levelRef = useRef<HTMLSpanElement>(null);
  const retardRef = useRef<HTMLSpanElement>(null);

  useAnimationFrame(() => {
    const state = store.latestState();
    if (levelRef.current !== null) {
      const index = state?.knockIndex ?? 0;
      const level = knockLevel(index);
      levelRef.current.textContent =
        level === 'none' ? LEVEL_TEXT.none : `${LEVEL_TEXT[level]} (${index.toFixed(1)})`;
      levelRef.current.dataset.level = level;
    }
    if (retardRef.current !== null) {
      retardRef.current.textContent = `${(state?.knockRetard_deg ?? 0).toFixed(1)}°`;
    }
  });

  const settings = knock ?? DEFAULT;
  const disabled = knock === null;
  return (
    <Panel title="Fuel & knock" subtitle="Too much ignition under load knocks and costs power">
      <div className="flex flex-wrap items-center gap-x-6 gap-y-3 text-sm">
        <label className="flex items-center gap-2 text-muted">
          Fuel
          <select
            value={settings.octane_RON}
            disabled={disabled}
            onChange={(event) => {
              store.setKnock({ ...settings, octane_RON: Number(event.target.value) });
              event.target.blur();
            }}
            className="h-8 rounded-md border border-line bg-canvas px-2 text-ink focus:border-accent focus:outline-none disabled:opacity-40"
          >
            {FUELS.map((fuel) => (
              <option key={fuel.octane_RON} value={fuel.octane_RON}>
                {fuel.label}
              </option>
            ))}
          </select>
        </label>
        <label className="flex cursor-pointer items-center gap-2">
          <input
            type="checkbox"
            checked={settings.controlEnabled}
            disabled={disabled}
            onChange={(event) => {
              store.setKnock({ ...settings, controlEnabled: event.target.checked });
            }}
            className="size-4 accent-accent"
          />
          Knock control
        </label>
        <span className="font-mono text-xs text-muted">
          <span
            ref={levelRef}
            className="rounded border border-line px-1.5 py-0.5 data-[level=heavy]:border-redline data-[level=heavy]:bg-redline data-[level=heavy]:text-canvas data-[level=light]:border-warn data-[level=light]:text-warn"
          />{' '}
          · takes back <span ref={retardRef} className="text-ink tabular-nums" />
        </span>
      </div>
    </Panel>
  );
}
