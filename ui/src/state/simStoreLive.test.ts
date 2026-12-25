import { describe, expect, it } from 'vitest';

import { OPEN_EXHAUST_SYSTEM, STOCK_EXHAUST_SYSTEM } from '../domain/exhaust.ts';
import { createTuneFile } from '../domain/tuneFile.ts';
import type {
  ClientMessage,
  EngineState,
  HelloPayload,
  ServerMessage,
  TableData,
} from '../protocol/messages.ts';
import type { ConnectionStatus, SimSource } from '../sim/SimSource.ts';
import { SimStore } from './simStore.ts';

/**
 * Test double for a live connection: the test decides what the "server" sends and inspects
 * what the store sent. Unlike FakeSimSource it answers nothing by itself.
 */
class ScriptedSource implements SimSource {
  readonly kind = 'live';
  readonly address = 'ws://test';
  readonly sent: ClientMessage[] = [];
  private messageListener: ((message: ServerMessage) => void) | null = null;
  private statusListener: ((status: ConnectionStatus) => void) | null = null;

  connect(): void {
    this.statusListener?.('connecting');
  }

  disconnect(): void {
    this.statusListener?.('disconnected');
  }

  send(message: ClientMessage): void {
    this.sent.push(message);
  }

  onMessage(listener: (message: ServerMessage) => void): () => void {
    this.messageListener = listener;
    return () => (this.messageListener = null);
  }

  onStatus(listener: (status: ConnectionStatus) => void): () => void {
    this.statusListener = listener;
    return () => (this.statusListener = null);
  }

  status(status: ConnectionStatus): void {
    this.statusListener?.(status);
  }

  server(message: Omit<ServerMessage, 'v'>): void {
    this.messageListener?.({ v: 1, ...message } as ServerMessage);
  }

  sentOfType<T extends ClientMessage['type']>(type: T): Extract<ClientMessage, { type: T }>[] {
    return this.sent.filter(
      (message): message is Extract<ClientMessage, { type: T }> => message.type === type,
    );
  }
}

const HELLO: HelloPayload = {
  protocolVersion: 1,
  simcore: '0.1.0',
  stateRate_Hz: 60,
  engine: {
    id: 'i6_30_na',
    name: 'test engine',
    cylinders: 6,
    displacement_l: 2.993,
    idle_rpm: 750,
    revLimit_rpm: 7000,
  },
  tables: [{ id: 'ignition', name: 'Ignition', unit: 'deg BTDC', editable: true }],
};

function ignition(values: number[][]): TableData {
  return {
    id: 'ignition',
    name: 'Ignition',
    unit: 'deg BTDC',
    editable: true,
    xAxis: { name: 'rpm', unit: '1/min', bins: [1000, 2000] },
    yAxis: { name: 'map', unit: 'kPa', bins: [30, 100] },
    min: -10,
    max: 50,
    values,
  };
}

const ORIGINAL = ignition([
  [20, 30],
  [10, 25],
]);

function connectedStore(): { store: SimStore; source: ScriptedSource } {
  const source = new ScriptedSource();
  const store = new SimStore(source);
  store.start();
  source.status('connected');
  source.server({ type: 'hello', payload: HELLO });
  source.server({ type: 'table', payload: ORIGINAL });
  return { store, source };
}

function ignitionValues(store: SimStore): number[][] | undefined {
  return store.getSnapshot().tables.get('ignition')?.values;
}

describe('SimStore with a live source', () => {
  it('fetches all tables and repeats the pedal after every hello', () => {
    const { store, source } = connectedStore();
    store.setPedal(0.3);
    source.status('disconnected');
    source.sent.length = 0;

    source.status('connected');
    source.server({ type: 'hello', payload: HELLO });
    expect(source.sentOfType('getTable').map((m) => m.payload.id)).toEqual(['ignition']);
    expect(source.sentOfType('setPedal').at(-1)?.payload.value).toBe(0.3);
  });

  it('sends the sound settings after hello and on change', () => {
    const source = new ScriptedSource();
    const store = new SimStore(source, { volume: 0.4, mute: true });
    store.start();
    source.status('connected');
    source.server({ type: 'hello', payload: HELLO });
    expect(source.sentOfType('setAudio').at(-1)?.payload).toEqual({ volume: 0.4, mute: true });

    store.setAudio({ volume: 1.5, mute: false });
    expect(store.getSnapshot().audio).toEqual({ volume: 1, mute: false });
    expect(source.sentOfType('setAudio').at(-1)?.payload).toEqual({ volume: 1, mute: false });
  });

  it('forgets the engine state and the sweep when the connection drops', () => {
    const { store, source } = connectedStore();
    source.server({
      type: 'dynoProgress',
      payload: { progress: 0.5, rpm: 4000 },
    });
    expect(store.getSnapshot().sweep.active).toBe(true);
    source.status('disconnected');
    expect(store.getSnapshot().sweep.active).toBe(false);
    expect(store.latestState()).toBeNull();
  });

  it('re-fetches a table when simcore rejects an edit', () => {
    const { store, source } = connectedStore();
    store.editTable('ignition', [{ x: 0, y: 0, value: 22 }]);
    const request = source.sentOfType('setTableCells')[0];
    source.sent.length = 0;

    source.server({ type: 'error', id: request?.id, payload: { message: 'invalid cell' } });
    expect(store.getSnapshot().toast).toEqual({ tone: 'error', text: 'invalid cell' });
    expect(source.sentOfType('getTable').map((m) => m.payload.id)).toEqual(['ignition']);

    source.server({ type: 'table', payload: ORIGINAL });
    expect(ignitionValues(store)).toEqual(ORIGINAL.values);
  });

  it('keeps the original tables across a reconnect to the same engine', () => {
    const { store, source } = connectedStore();
    store.editTable('ignition', [{ x: 0, y: 0, value: 22 }]);
    source.status('connected');
    source.server({ type: 'hello', payload: HELLO });
    source.server({
      type: 'table',
      payload: ignition([
        [22, 30],
        [10, 25],
      ]),
    });
    expect(store.getSnapshot().originalTables.get('ignition')?.values).toEqual(ORIGINAL.values);
  });

  it('exports, imports and reverts a tune, each import being one undo step', () => {
    const { store, source } = connectedStore();
    store.editTable('ignition', [{ x: 1, y: 1, value: 20 }]);
    const tune = store.exportTune(new Date(2026, 10, 19));
    expect(tune?.tables.ignition?.values).toEqual([
      [20, 30],
      [10, 20],
    ]);

    store.revertToOriginal();
    expect(ignitionValues(store)).toEqual(ORIGINAL.values);

    const changed = store.importTune(JSON.stringify(tune));
    expect(changed).toBe(1);
    expect(ignitionValues(store)?.[1]?.[1]).toBe(20);
    expect(source.sentOfType('setTableCells').at(-1)?.payload.cells).toEqual([
      { x: 1, y: 1, value: 20 },
    ]);

    store.undo();
    expect(ignitionValues(store)).toEqual(ORIGINAL.values);
  });

  it('rejects a tune for another engine without changing anything', () => {
    const { store } = connectedStore();
    const tune = createTuneFile(
      'v8',
      [
        ignition([
          [0, 0],
          [0, 0],
        ]),
      ],
      new Date(),
    );
    expect(() => store.importTune(JSON.stringify(tune))).toThrow(/engine 'v8'/);
    expect(ignitionValues(store)).toEqual(ORIGINAL.values);
  });

  it('notes the tune of the sweep on the dyno run', () => {
    const { store, source } = connectedStore();
    store.editTable('ignition', [
      { x: 0, y: 0, value: 17 },
      { x: 1, y: 0, value: 27 },
    ]);
    store.startSweep({ rpmFrom: 1000, rpmTo: 2000 });
    store.editTable('ignition', [{ x: 0, y: 1, value: 0 }]); // after the start: not in the note
    source.server({
      type: 'dynoResult',
      payload: {
        kind: 'engine',
        gear: null,
        rpm: [1000],
        torque_Nm: [250],
        power_kW: [26],
        lambda: [0.88],
        map_kPa: [100],
        ignition_deg: [17],
        egt_C: [780],
        airflow_kg_s: [0.02],
      },
    });
    expect(store.getSnapshot().runs[0]?.note).toBe('ignition: 2 cells, mean −3.0 deg BTDC');
  });
});

describe('SimStore overrun settings', () => {
  it('asks for them after hello, keeps the first as original and reverts to it', () => {
    const { store, source } = connectedStore();
    expect(source.sentOfType('getOverrunSettings')).toHaveLength(1);
    const stock = { fuelCut: true, retard_deg: 0, enrichment_pct: 0 };
    source.server({ type: 'overrunSettings', payload: stock });
    expect(store.getSnapshot().overrun).toEqual(stock);

    const pops = { fuelCut: false, retard_deg: 35, enrichment_pct: 10 };
    store.setOverrun(pops);
    expect(store.getSnapshot().overrun).toEqual(pops); // optimistic
    expect(source.sentOfType('setOverrunSettings').at(-1)?.payload).toEqual(pops);
    source.server({ type: 'overrunSettings', payload: pops });
    expect(store.getSnapshot().originalOverrun).toEqual(stock);

    store.revertToOriginal();
    expect(source.sentOfType('setOverrunSettings').at(-1)?.payload).toEqual(stock);
  });

  it('asks again when simcore rejects a change', () => {
    const { store, source } = connectedStore();
    store.setOverrun({ fuelCut: false, retard_deg: 99, enrichment_pct: 0 });
    const request = source.sentOfType('setOverrunSettings').at(-1);
    source.sent.length = 0;
    source.server({
      type: 'error',
      id: request?.id,
      payload: { message: 'overrun retard must be 0..60 deg' },
    });
    expect(source.sentOfType('getOverrunSettings')).toHaveLength(1);
  });

  it('saves the overrun settings in the tune file and loads them back', () => {
    const { store, source } = connectedStore();
    const pops = { fuelCut: false, retard_deg: 35, enrichment_pct: 10 };
    source.server({ type: 'overrunSettings', payload: pops });
    const tune = store.exportTune(new Date(2026, 10, 22));
    expect(tune?.overrun).toEqual(pops);
    source.server({
      type: 'overrunSettings',
      payload: { fuelCut: true, retard_deg: 0, enrichment_pct: 0 },
    });
    store.importTune(JSON.stringify(tune));
    expect(source.sentOfType('setOverrunSettings').at(-1)?.payload).toEqual(pops);
  });
});

describe('SimStore launch control', () => {
  const stock = { enabled: false, launch_rpm: 4000, retard_deg: 0, flatShift: false };
  const twoStep = { enabled: true, launch_rpm: 4000, retard_deg: 10, flatShift: false };

  it('asks for the settings after hello, changes them optimistically and reverts', () => {
    const { store, source } = connectedStore();
    expect(source.sentOfType('getLaunchSettings')).toHaveLength(1);
    source.server({ type: 'launchSettings', payload: stock });
    store.setLaunch(twoStep);
    expect(store.getSnapshot().launch).toEqual(twoStep);
    expect(source.sentOfType('setLaunchSettings').at(-1)?.payload).toEqual(twoStep);
    store.revertToOriginal();
    expect(source.sentOfType('setLaunchSettings').at(-1)?.payload).toEqual(stock);
  });

  it('asks again when simcore rejects a change', () => {
    const { store, source } = connectedStore();
    store.setLaunch({ enabled: true, launch_rpm: 9000, retard_deg: 10, flatShift: false });
    const request = source.sentOfType('setLaunchSettings').at(-1);
    source.sent.length = 0;
    source.server({
      type: 'error',
      id: request?.id,
      payload: { message: 'launch speed must be 2000..6500 1/min' },
    });
    expect(source.sentOfType('getLaunchSettings')).toHaveLength(1);
  });

  it('sends the launch button and releases it after a reconnect', () => {
    const { store, source } = connectedStore();
    expect(source.sentOfType('setLaunchSwitch').at(-1)?.payload).toEqual({ held: false });
    source.sent.length = 0;
    store.setLaunchSwitch(true);
    store.setLaunchSwitch(true); // key repeat: sent only once
    expect(source.sentOfType('setLaunchSwitch').map((m) => m.payload)).toEqual([{ held: true }]);
    expect(store.getSnapshot().launchSwitch).toBe(true);
    source.server({ type: 'hello', payload: HELLO });
    expect(store.getSnapshot().launchSwitch).toBe(false);
    expect(source.sentOfType('setLaunchSwitch').at(-1)?.payload).toEqual({ held: false });
  });

  it('saves the launch settings in the tune file and loads them back', () => {
    const { store, source } = connectedStore();
    source.server({ type: 'launchSettings', payload: twoStep });
    const tune = store.exportTune(new Date(2026, 10, 28));
    expect(tune?.launch).toEqual(twoStep);
    source.server({ type: 'launchSettings', payload: stock });
    store.importTune(JSON.stringify(tune));
    expect(source.sentOfType('setLaunchSettings').at(-1)?.payload).toEqual(twoStep);
  });
});

describe('SimStore drivetrain', () => {
  function stateWith(gear: number, dynoMode: EngineState['dynoMode'] = 'free'): EngineState {
    return {
      t_s: 1,
      rpm: 3000,
      pedal: 0,
      map_kPa: 50,
      lambda: 1,
      lambdaTarget: 1,
      ignition_deg: 30,
      torque_Nm: 50,
      power_kW: 15,
      airflow_kg_s: 0.03,
      fuelflow_kg_s: 0.002,
      egt_C: 600,
      dynoMode,
      sweepProgress: 0,
      cutActive: false,
      gear,
    };
  }

  it('shifts up and down from the gear simcore reports, within 0..6', () => {
    const { store, source } = connectedStore();
    source.server({ type: 'state', payload: stateWith(2) });
    store.shiftBy(1);
    store.shiftBy(-1);
    expect(source.sentOfType('shift').map((m) => m.payload.gear)).toEqual([3, 1]);
    source.server({ type: 'state', payload: stateWith(0) });
    store.shiftBy(-1); // no reverse gear
    expect(source.sentOfType('shift')).toHaveLength(2);
  });

  it('sends the clutch pedal once per change and releases it after a reconnect', () => {
    const { store, source } = connectedStore();
    source.sent.length = 0;
    store.setClutch(true);
    store.setClutch(true);
    expect(source.sentOfType('setClutch').map((m) => m.payload)).toEqual([{ pressed: true }]);
    source.server({ type: 'hello', payload: HELLO });
    expect(store.getSnapshot().clutchPressed).toBe(false);
    expect(source.sentOfType('setClutch').at(-1)?.payload).toEqual({ pressed: false });
  });

  it('sends the brake pedal once per change and releases it after a reconnect', () => {
    const { store, source } = connectedStore();
    source.sent.length = 0;
    store.setBrake(true);
    store.setBrake(true);
    expect(source.sentOfType('setBrake').map((m) => m.payload)).toEqual([{ value: 1 }]);
    source.server({ type: 'hello', payload: HELLO });
    expect(store.getSnapshot().brakePressed).toBe(false);
    expect(source.sentOfType('setBrake').at(-1)?.payload).toEqual({ value: 0 });
  });

  it('runs a roller run like a sweep and names the gear in the run', () => {
    const { store, source } = connectedStore();
    store.startRollerRun(4);
    expect(source.sentOfType('startRollerRun').at(-1)?.payload).toEqual({ gear: 4 });
    source.server({ type: 'state', payload: stateWith(4, 'roller') });
    expect(store.getSnapshot().sweep.active).toBe(true);
    source.server({
      type: 'dynoResult',
      payload: {
        kind: 'roller',
        gear: 4,
        rpm: [1500],
        torque_Nm: [240],
        power_kW: [37],
        lambda: [0.88],
        map_kPa: [100],
        ignition_deg: [12],
        egt_C: [780],
        airflow_kg_s: [0.03],
      },
    });
    const run = store.getSnapshot().runs.at(-1);
    expect(run?.label).toBe('Run 1 · roller 4th');
    expect(store.getSnapshot().sweep.active).toBe(false);
  });
});

describe('changing the engine', () => {
  const BOOST = {
    closedLoop: true,
    kp_pct_per_kPa: 0.4,
    ki_pct_per_kPa_s: 0.8,
    kd_pct_s_per_kPa: 0.02,
    overboostCut_kPaAbs: 260,
    blowOff: 'atmospheric' as const,
  };
  const TURBO: HelloPayload = {
    ...HELLO,
    engine: { ...HELLO.engine, id: 'i6_30_turbo', gears: 5, charging: 'turbo' },
  };

  function connected(): { source: ScriptedSource; store: SimStore } {
    const source = new ScriptedSource();
    const store = new SimStore(source);
    store.start();
    source.status('connected');
    source.server({ type: 'hello', payload: HELLO });
    source.server({
      type: 'table',
      payload: ignition([
        [10, 10],
        [20, 20],
      ]),
    });
    return { source, store };
  }

  it('forgets tables, settings and undo steps of the old engine', () => {
    const { source, store } = connected();
    source.server({ type: 'boostSettings', payload: BOOST });
    store.editTable('ignition', [{ x: 0, y: 0, value: 12 }]);
    store.loadEngine('i6_30_turbo');
    expect(store.getSnapshot().engineLoading).toBe('i6_30_turbo');
    source.server({ type: 'hello', payload: TURBO });
    const snapshot = store.getSnapshot();
    expect(snapshot.engineLoading).toBeNull();
    expect(snapshot.tables.size).toBe(0);
    expect(snapshot.canUndo).toBe(false);
    expect(snapshot.boost).toBeNull();
    expect(source.sentOfType('getBoostSettings')).toHaveLength(2); // once per hello
  });

  it('keeps the tables when the same engine reconnects', () => {
    const { source, store } = connected();
    source.server({ type: 'hello', payload: HELLO });
    expect(store.getSnapshot().tables.size).toBe(1);
  });

  it('unlocks the selection again if the engine cannot be loaded', () => {
    const { source, store } = connected();
    store.loadEngine('w16');
    const id = source.sentOfType('loadEngine')[0]?.id;
    source.server({ type: 'error', id, payload: { message: 'unknown engine' } });
    expect(store.getSnapshot().engineLoading).toBeNull();
    expect(store.getSnapshot().toast?.text).toBe('unknown engine');
  });

  it('asks for the real settings after a rejected change', () => {
    const { source, store } = connected();
    store.setBoost({ ...BOOST, kp_pct_per_kPa: 99 });
    const id = source.sentOfType('setBoostSettings')[0]?.id;
    source.server({ type: 'error', id, payload: { message: 'too much' } });
    expect(source.sentOfType('getBoostSettings')).toHaveLength(2);
  });

  it('reverts boost and knock settings to the stock tune', () => {
    const { source, store } = connected();
    source.server({ type: 'boostSettings', payload: BOOST });
    store.setBoost({ ...BOOST, blowOff: 'none' });
    store.revertToOriginal();
    expect(store.getSnapshot().boost).toEqual(BOOST);
  });

  it('handles the supercharger pulley only for engines that have one', () => {
    const { source, store } = connected();
    expect(source.sentOfType('getSuperchargerSettings')).toHaveLength(0);
    source.server({
      type: 'hello',
      payload: { ...HELLO, engine: { ...HELLO.engine, id: 'v8', charging: 'screw' } },
    });
    expect(source.sentOfType('getSuperchargerSettings')).toHaveLength(1);
    source.server({ type: 'superchargerSettings', payload: { beltRatio: 2.2 } });
    store.setSupercharger({ beltRatio: 2.6 });
    expect(store.getSnapshot().supercharger).toEqual({ beltRatio: 2.6 });

    const id = source.sentOfType('setSuperchargerSettings')[0]?.id;
    source.server({ type: 'error', id, payload: { message: 'too small a pulley' } });
    expect(source.sentOfType('getSuperchargerSettings')).toHaveLength(2);

    store.revertToOriginal();
    expect(store.getSnapshot().supercharger).toEqual({ beltRatio: 2.2 });
  });

  it('changes the exhaust header and reverts only its length', () => {
    const { source, store } = connected();
    expect(source.sentOfType('getExhaustSettings')).toHaveLength(1);
    store.setExhaust({ primaryLength_m: 0.9, pulseModel: 'classic', ...STOCK_EXHAUST_SYSTEM });
    expect(source.sentOfType('setExhaustSettings')).toHaveLength(0); // nothing known yet

    const stock = { stockPrimaryLength_m: 0.55, affectsTorque: true };
    source.server({
      type: 'exhaustSettings',
      payload: { primaryLength_m: 0.55, pulseModel: 'classic', ...STOCK_EXHAUST_SYSTEM, ...stock },
    });
    store.setExhaust({ primaryLength_m: 0.95, pulseModel: 'gasDynamics', ...OPEN_EXHAUST_SYSTEM });
    expect(store.getSnapshot().exhaust).toEqual({
      primaryLength_m: 0.95,
      pulseModel: 'gasDynamics',
      ...OPEN_EXHAUST_SYSTEM,
      ...stock,
    });

    const id = source.sentOfType('setExhaustSettings')[0]?.id;
    source.server({ type: 'error', id, payload: { message: 'too long' } });
    expect(source.sentOfType('getExhaustSettings')).toHaveLength(2);

    store.revertToOriginal();
    expect(source.sentOfType('setExhaustSettings').at(-1)?.payload).toEqual({
      primaryLength_m: 0.55,
      pulseModel: 'gasDynamics',
      ...STOCK_EXHAUST_SYSTEM,
    });
  });
});
