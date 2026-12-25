import { useRef } from 'react';

import type { EngineState } from '../../protocol/messages.ts';
import { useStore } from '../../state/StoreContext.ts';
import { Button } from '../controls/Button.tsx';
import { Panel } from '../layout/Panel.tsx';
import { useAnimationFrame } from '../useAnimationFrame.ts';

const AMBIENT_C = 25;
const WARM_C = 90;

/** Share of the warm-up that is done, in percent (for the bar). */
function warmUpProgress_pct(coolant_C: number): number {
  return Math.min(Math.max((coolant_C - AMBIENT_C) / (WARM_C - AMBIENT_C), 0), 1) * 100;
}

function setText(element: HTMLElement | null, text: string): void {
  if (element !== null) {
    element.textContent = text;
  }
}

/** Cold start and what the ECU does until the catalyst converts (research.md §3.6). */
export function WarmUpPanel() {
  const store = useStore();
  const coolant = useRef<HTMLSpanElement>(null);
  const bar = useRef<HTMLDivElement>(null);
  const catalyst = useRef<HTMLSpanElement>(null);
  const target = useRef<HTMLSpanElement>(null);
  const lamp = useRef<HTMLSpanElement>(null);

  useAnimationFrame(() => {
    const state: EngineState | null = store.latestState();
    const coolant_C = state?.coolant_C;
    setText(coolant.current, coolant_C === undefined ? '—' : `${coolant_C.toFixed(0)} °C`);
    setText(
      catalyst.current,
      state?.catalyst_C === undefined ? '—' : `${state.catalyst_C.toFixed(0)} °C`,
    );
    setText(
      target.current,
      state?.idleTarget_rpm === undefined ? '—' : `${state.idleTarget_rpm.toFixed(0)} /min`,
    );
    if (bar.current !== null) {
      bar.current.style.width = `${warmUpProgress_pct(coolant_C ?? AMBIENT_C).toFixed(1)}%`;
    }
    if (lamp.current !== null) {
      lamp.current.dataset.active = String(state?.catalystHeating ?? false);
    }
  });

  return (
    <Panel
      title="Cold start · warm-up"
      subtitle="Raised idle and late ignition heat the catalyst, thick oil costs power"
      actions={
        <div className="flex gap-1.5">
          <Button
            onClick={() => {
              store.startEngine(false);
            }}
            title="Restart at running temperature"
          >
            Warm start
          </Button>
          <Button
            variant="primary"
            onClick={() => {
              store.startEngine(true);
            }}
            title="Everything at 25 °C, then the starter; the gearbox goes to neutral"
          >
            Cold start
          </Button>
        </div>
      }
    >
      <div className="h-1.5 overflow-hidden rounded bg-raised" aria-hidden>
        <div ref={bar} className="h-full rounded bg-accent" />
      </div>
      <div className="mt-3 flex flex-wrap items-center gap-x-6 gap-y-2 font-mono text-xs text-muted">
        <span>
          coolant <span ref={coolant} className="text-sm text-ink tabular-nums" />
        </span>
        <span>
          catalyst <span ref={catalyst} className="text-sm text-ink tabular-nums" />
        </span>
        <span>
          idle target <span ref={target} className="text-sm text-ink tabular-nums" />
        </span>
        <span
          ref={lamp}
          className="rounded border border-line px-1.5 py-0.5 data-[active=true]:border-accent data-[active=true]:bg-accent data-[active=true]:text-canvas"
          title="Lit while the ECU heats the catalyst"
        >
          CAT HEATING
        </span>
      </div>
    </Panel>
  );
}
