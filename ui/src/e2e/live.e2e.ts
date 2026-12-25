/**
 * End-to-end test against a running simcore (acceptance criterion of iteration 6):
 * change the ignition table, start a sweep and see a different torque curve.
 *
 *   ./build/debug/core/simcore --no-audio &   # from the repository root
 *   cd ui && npm run test:e2e             # VITE_SIMCORE_URL overrides ws://127.0.0.1:47800
 *
 * It uses the real WebSocketSimSource and SimStore, i.e. the same code as the browser
 * (Node 22 has a built-in WebSocket client).
 */
import { afterAll, beforeAll, describe, expect, it } from 'vitest';

import type { DynoRun } from '../state/dynoRuns.ts';
import { OPEN_EXHAUST_SYSTEM, STOCK_EXHAUST_SYSTEM } from '../domain/exhaust.ts';
import { selectAll } from '../domain/selection.ts';
import { adjustCells } from '../domain/tableEdit.ts';
import { simcoreUrl } from '../sim/createSource.ts';
import { WebSocketSimSource } from '../sim/live/WebSocketSimSource.ts';
import { peakOf } from '../state/dynoRuns.ts';
import { SimStore } from '../state/simStore.ts';

const URL = simcoreUrl();
const SWEEP = { rpmFrom: 2000, rpmTo: 4500, rate_rpm_s: 1000, pedal: 1 };
/** 5 deg later ignition costs a few percent of torque (research.md §2.7). */
const RETARD_DEG = -5;
const POLL_MS = 50;
const TIMEOUT_MS = 20_000;

/** The latest dyno run once it is another one than `before`; old runs drop out of the list. */
function newRun(store: SimStore, before: DynoRun | undefined): DynoRun | undefined {
  const latest = store.getSnapshot().runs.at(-1);
  return latest === before ? undefined : latest;
}

async function waitFor<T>(what: string, read: () => T | undefined | null | false): Promise<T> {
  const deadline = Date.now() + TIMEOUT_MS;
  for (;;) {
    const value = read();
    if (value !== undefined && value !== null && value !== false) {
      return value;
    }
    if (Date.now() > deadline) {
      throw new Error(`timed out waiting for ${what} (is simcore running at ${URL}?)`);
    }
    await new Promise((resolve) => setTimeout(resolve, POLL_MS));
  }
}

describe('UI store against a live simcore', () => {
  const store = new SimStore(new WebSocketSimSource({ url: URL }));

  beforeAll(async () => {
    store.start();
    await waitFor('all tables', () => {
      const snapshot = store.getSnapshot();
      return snapshot.hello !== null && snapshot.tables.size === snapshot.hello.tables.length;
    });
    // Start from the delivered tune, even if an earlier run left simcore modified.
    store.revertToOriginal();
  });

  afterAll(() => {
    store.revertToOriginal();
    store.stop();
  });

  it('is told whether simcore plays sound', () => {
    const audio = store.getSnapshot().hello?.audio;
    expect(audio).toBeDefined();
    expect(typeof audio?.device).toBe('string');
  });

  it('receives state at about 60 Hz', async () => {
    const first = await waitFor('state', () => store.latestState());
    await new Promise((resolve) => setTimeout(resolve, 500));
    const later = await waitFor('newer state', () => store.latestState());
    expect(later.t_s - first.t_s).toBeGreaterThan(0.3);
    expect(later.rpm).toBeGreaterThan(500);
  });

  it(
    'shows less torque after retarding the ignition',
    async () => {
      store.startSweep(SWEEP);
      const baseline = await waitFor('run 1', () => store.getSnapshot().runs[0]);

      store.editTableWith('ignition', (table) =>
        adjustCells(table, selectAll(table.xAxis.bins.length, table.yAxis.bins.length), RETARD_DEG),
      );
      // One socket keeps the order: simcore applies the edit before it starts the sweep.
      store.startSweep(SWEEP);
      const retarded = await waitFor('run 2', () => store.getSnapshot().runs[1]);

      const peak = (run: typeof baseline) =>
        peakOf(run.result.torque_Nm, run.result.rpm)?.value ?? 0;
      expect(baseline.note).toBe('original tune');
      expect(retarded.note).toMatch(/^ignition: \d+ cells, mean −5\.0 deg BTDC$/);
      expect(peak(retarded)).toBeLessThan(peak(baseline) * 0.99);
      expect(peak(retarded)).toBeGreaterThan(peak(baseline) * 0.85);
    },
    2 * TIMEOUT_MS,
  );

  it(
    'holds the launch speed with the 2-step and revs on after release (iteration 7c)',
    async () => {
      store.setLaunch({ enabled: true, launch_rpm: 4000, retard_deg: 10, flatShift: false });
      store.setLaunchSwitch(true);
      store.setPedal(1);
      const held = await waitFor('2-step at the launch speed', () => {
        const state = store.latestState();
        return state?.launchActive === true && state.rpm > 3800 ? state : null;
      });
      await new Promise((resolve) => setTimeout(resolve, 1000));
      const later = await waitFor('state', () => store.latestState());
      expect(held.launchSwitch).toBe(true);
      expect(later.rpm).toBeLessThan(4150);

      store.setLaunchSwitch(false);
      await waitFor('revs above the launch speed', () => {
        const state = store.latestState();
        return state !== null && !state.launchActive && state.rpm > 5000;
      });
      store.setPedal(0);
    },
    TIMEOUT_MS,
  );

  it(
    'drives off on the roller dyno in 1st gear and goes back to neutral (iteration 10)',
    async () => {
      await waitFor('neutral', () => store.latestState()?.gear === 0);
      store.setClutch(true);
      store.shiftBy(1);
      await waitFor('1st gear', () => store.latestState()?.gear === 1);
      store.setPedal(0.6);
      store.setClutch(false);
      const moving = await waitFor('the car moving with a locked clutch', () => {
        const state = store.latestState();
        return state?.clutchLocked === true && (state.vehicleSpeed_kmh ?? 0) > 10 ? state : null;
      });
      expect(moving.wheelTorque_Nm ?? 0).toBeGreaterThan(0);
      store.setPedal(0);
      store.setClutch(true);
      store.setBrake(true);
      await waitFor('the braked car standing', () => store.latestState()?.vehicleSpeed_kmh === 0);
      store.setBrake(false);
      store.shiftBy(-1);
      await waitFor('neutral again', () => store.latestState()?.gear === 0);
      store.setClutch(false);
    },
    TIMEOUT_MS,
  );

  it(
    'switches to the turbo engine, builds boost and switches back (iteration 8)',
    async () => {
      const original = store.getSnapshot().hello?.engine.id ?? '';
      const loaded = (id: string) => () => {
        const { hello, tables } = store.getSnapshot();
        return hello?.engine.id === id && tables.size === hello.tables.length;
      };
      store.loadEngine('i6_30_turbo');
      await waitFor('the turbo engine', loaded('i6_30_turbo'));
      expect(store.getSnapshot().tables.has('boostTarget')).toBe(true);
      store.startSweep({ rpmFrom: 2500, rpmTo: 4000, rate_rpm_s: 1000, pedal: 1 });
      await waitFor('boost', () => (store.latestState()?.boost_kPa ?? 0) > 60);
      const run = await waitFor('the turbo run', () =>
        store.getSnapshot().runs.find((candidate) => candidate.engine.includes('turbo')),
      );
      expect(peakOf(run.result.torque_Nm, run.result.rpm)?.value ?? 0).toBeGreaterThan(400);
      store.loadEngine(original);
      await waitFor('the original engine', loaded(original));
      expect(store.latestState()?.boost_kPa ?? null).toBeNull();
    },
    2 * TIMEOUT_MS,
  );

  it(
    'a smaller pulley gives the supercharged V8 more boost (iteration 9)',
    async () => {
      const original = store.getSnapshot().hello?.engine.id ?? '';
      const loaded = (id: string) => () => {
        const { hello, tables } = store.getSnapshot();
        return hello?.engine.id === id && tables.size === hello.tables.length;
      };
      const peakBoost = async (runs: number) => {
        store.startSweep({ rpmFrom: 2500, rpmTo: 4000, rate_rpm_s: 1000, pedal: 1 });
        const run = await waitFor('the run', () => store.getSnapshot().runs[runs]);
        return Math.max(...run.result.map_kPa);
      };
      store.loadEngine('v8_62_supercharged');
      await waitFor('the V8', loaded('v8_62_supercharged'));
      const stock = await waitFor('the pulley', () => store.getSnapshot().supercharger);
      const runs = store.getSnapshot().runs.length;
      const stockBoost = await peakBoost(runs);
      store.setSupercharger({ beltRatio: stock.beltRatio + 0.4 });
      expect(await peakBoost(runs + 1)).toBeGreaterThan(stockBoost + 10);
      store.loadEngine(original);
      await waitFor('the original engine', loaded(original));
      expect(store.getSnapshot().supercharger).toBeNull();
    },
    2 * TIMEOUT_MS,
  );

  it(
    'an open exhaust gives a little more torque at high speed',
    async () => {
      const exhaust = await waitFor('the exhaust', () => store.getSnapshot().exhaust);
      const run = async () => {
        const before = store.getSnapshot().runs.at(-1);
        store.startSweep({ rpmFrom: 5800, rpmTo: 6400, rate_rpm_s: 600, pedal: 1 });
        const { result } = await waitFor('the run', () => newRun(store, before));
        return Math.max(...result.torque_Nm);
      };
      const { primaryLength_m, pulseModel } = exhaust;
      const stock = await run();
      store.setExhaust({ primaryLength_m, pulseModel, ...OPEN_EXHAUST_SYSTEM });
      const open = await run();
      store.setExhaust({ primaryLength_m, pulseModel, ...STOCK_EXHAUST_SYSTEM });
      expect(open).toBeGreaterThan(stock + 1);
      expect(open).toBeLessThan(stock + 10);
    },
    2 * TIMEOUT_MS,
  );

  it(
    'a longer exhaust header changes the torque curve and the lambda',
    async () => {
      const exhaust = await waitFor('the exhaust', () => store.getSnapshot().exhaust);
      const run = async () => {
        const before = store.getSnapshot().runs.at(-1);
        store.startSweep({ rpmFrom: 5200, rpmTo: 5800, rate_rpm_s: 600, pedal: 1 });
        const { result } = await waitFor('the run', () => newRun(store, before));
        return result;
      };
      const stock = await run();
      store.setExhaust({ ...STOCK_EXHAUST_SYSTEM, primaryLength_m: 0.95, pulseModel: 'classic' });
      const longPipes = await run();
      store.setExhaust({
        ...STOCK_EXHAUST_SYSTEM,
        primaryLength_m: exhaust.stockPrimaryLength_m,
        pulseModel: exhaust.pulseModel,
      });
      expect(Math.max(...longPipes.torque_Nm)).toBeGreaterThan(Math.max(...stock.torque_Nm) + 5);
      // More air than the ECU expects: the mixture gets leaner until the VE table is corrected.
      expect(longPipes.lambda.at(-1)).toBeGreaterThan((stock.lambda.at(-1) ?? 0) + 0.02);
    },
    2 * TIMEOUT_MS,
  );

  it(
    'raises the idle after a cold start and drops it once warm',
    async () => {
      store.startEngine(true);
      await waitFor('catalyst heating', () => store.latestState()?.catalystHeating);
      const cold = store.latestState();
      expect(cold?.idleTarget_rpm).toBeGreaterThan(1100);
      expect(cold?.coolant_C).toBeLessThan(40);
      store.startEngine(false);
      await waitFor('warm engine', () => store.latestState()?.catalystHeating === false);
      expect(store.latestState()?.coolant_C).toBeCloseTo(90, 0);
    },
    TIMEOUT_MS,
  );
});
