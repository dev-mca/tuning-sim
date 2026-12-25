import { superchargerName } from '../domain/charging.ts';
import { STOCK_EXHAUST_SYSTEM } from '../domain/exhaust.ts';
import { EditHistory, type EditStep } from '../domain/editHistory.ts';
import { applyCells, readCells } from '../domain/tableEdit.ts';
import {
  createTuneFile,
  differingCells,
  parseTuneFile,
  type TuneFile,
  tuneChanges,
} from '../domain/tuneFile.ts';
import {
  type AudioSettings,
  type BoostSettings,
  type CellValue,
  type ClientMessage,
  type DynoResultPayload,
  type EngineState,
  type HelloPayload,
  type KnockSettings,
  type LaunchSettings,
  type OverrunSettings,
  PROTOCOL_VERSION,
  type ServerMessage,
  type StartSweepPayload,
  type ExhaustSettings,
  type ExhaustSettingsPayload,
  type SuperchargerSettings,
  type TableData,
  type TableId,
} from '../protocol/messages.ts';
import type { ConnectionStatus, SimSource, SourceKind } from '../sim/SimSource.ts';
import { addRun, type DynoRun, removeRun, toggleRun } from './dynoRuns.ts';
import { describeDifferences, tuneDifferences } from './tuneSummary.ts';

export interface SweepStatus {
  active: boolean;
  progress: number;
  rpm: number;
}

/**
 * Everything React renders from. It changes rarely (connection, tables, runs, sweep), so a new
 * snapshot object per change is cheap. The 60 Hz engine state is deliberately NOT in here:
 * re-rendering React 60 times a second would be wasteful; gauges read it per animation frame
 * through `latestState()` instead.
 */
export interface SimSnapshot {
  sourceKind: SourceKind;
  status: ConnectionStatus;
  hello: HelloPayload | null;
  tables: ReadonlyMap<TableId, TableData>;
  /** Tables as first received, to mark edited cells. */
  originalTables: ReadonlyMap<TableId, TableData>;
  runs: readonly DynoRun[];
  sweep: SweepStatus;
  /** Discrete engine flags that the React UI shows; changes at most a few times a second. */
  engineMode: { dynoMode: EngineState['dynoMode']; cutActive: boolean };
  canUndo: boolean;
  canRedo: boolean;
  /** Short message for the user: errors from the simulation or results such as "tune loaded". */
  toast: Toast | null;
  /** Where the source connects to, shown when the connection is down. */
  sourceAddress: string;
  /** The user's sound settings; sent to simcore after every hello. */
  audio: AudioSettings;
  /** ECU overrun settings (pops & bangs); null until simcore reported them. */
  overrun: OverrunSettings | null;
  /** Overrun settings as first received, for "revert". */
  originalOverrun: OverrunSettings | null;
  /** ECU launch control (2-step) settings; null until simcore reported them. */
  launch: LaunchSettings | null;
  /** Launch settings as first received, for "revert". */
  originalLaunch: LaunchSettings | null;
  /** Boost controller settings; null until simcore reported them. */
  boost: BoostSettings | null;
  /** Boost settings as first received, for "revert". */
  originalBoost: BoostSettings | null;
  /** Fuel and knock control; null until simcore reported them. */
  knock: KnockSettings | null;
  /** Knock settings as first received, for "revert". */
  originalKnock: KnockSettings | null;
  /** Supercharger pulley; null until simcore reported it, and for engines without one. */
  supercharger: SuperchargerSettings | null;
  /** The pulley as first received, for "revert". */
  originalSupercharger: SuperchargerSettings | null;
  /** Exhaust manifold and pulse model; null until simcore reported them. */
  exhaust: ExhaustSettingsPayload | null;
  /** Engine that was requested but does not run yet. */
  engineLoading: string | null;
  /** Whether the user holds the launch button (a live input like the pedal). */
  launchSwitch: boolean;
  /** Whether the user presses the clutch pedal (live input, iteration 10). */
  clutchPressed: boolean;
  /** Whether the user presses the brake pedal (live input, iteration 10b). */
  brakePressed: boolean;
}

export interface Toast {
  tone: 'error' | 'info';
  text: string;
}

/** For simcore versions that do not report the number of gears in hello. */
const DEFAULT_GEARS = 6;

/** Settings that belong to one engine; unknown again after another engine was loaded. */
const UNKNOWN_SETTINGS = {
  overrun: null,
  originalOverrun: null,
  launch: null,
  originalLaunch: null,
  boost: null,
  originalBoost: null,
  knock: null,
  originalKnock: null,
  supercharger: null,
  exhaust: null,
  originalSupercharger: null,
};

function ordinal(gear: number): string {
  const suffix = gear === 1 ? 'st' : gear === 2 ? 'nd' : gear === 3 ? 'rd' : 'th';
  return `${String(gear)}${suffix}`;
}

const IDLE_SWEEP: SweepStatus = { active: false, progress: 0, rpm: 0 };

export const DEFAULT_AUDIO: AudioSettings = { volume: 0.7, mute: false };

/** What a request was about, so an error reply can be handled (e.g. re-fetch a table). */
interface PendingRequest {
  type: ClientMessage['type'];
  tableId?: TableId;
}

/**
 * Connects a SimSource to the UI (Java analogy: an observable service with listeners).
 * It implements the subscribe/getSnapshot contract of React's useSyncExternalStore.
 */
export class SimStore {
  private readonly source: SimSource;
  private readonly history = new EditHistory();
  private readonly listeners = new Set<() => void>();
  private readonly unsubscribers: (() => void)[] = [];
  private snapshot: SimSnapshot;
  private state: EngineState | null = null;
  private nextRequestId = 1;
  private nextRunNumber = 1;
  private pedal = 0;
  /** Description of the tune at the start of the running sweep, for the run's note. */
  private sweepTune: string | null = null;
  private readonly pending = new Map<string, PendingRequest>();

  constructor(source: SimSource, audio: AudioSettings = DEFAULT_AUDIO) {
    this.source = source;
    this.snapshot = {
      sourceKind: source.kind,
      status: 'disconnected',
      hello: null,
      tables: new Map(),
      originalTables: new Map(),
      runs: [],
      sweep: IDLE_SWEEP,
      engineMode: { dynoMode: 'free', cutActive: false },
      canUndo: false,
      canRedo: false,
      toast: null,
      sourceAddress: source.address,
      audio,
      ...UNKNOWN_SETTINGS,
      engineLoading: null,
      launchSwitch: false,
      clutchPressed: false,
      brakePressed: false,
    };
  }

  start(): void {
    this.unsubscribers.push(
      this.source.onMessage((message) => {
        this.handle(message);
      }),
      this.source.onStatus((status) => {
        this.handleStatus(status);
      }),
    );
    this.source.connect();
  }

  stop(): void {
    this.source.disconnect();
    for (const unsubscribe of this.unsubscribers.splice(0)) {
      unsubscribe();
    }
  }

  // --- useSyncExternalStore contract -------------------------------------------------------

  readonly subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  };

  readonly getSnapshot = (): SimSnapshot => this.snapshot;

  /** The most recent 60 Hz state, read by animation-frame loops (gauges, live cursor). */
  latestState(): EngineState | null {
    return this.state;
  }

  // --- commands --------------------------------------------------------------------------

  setPedal(value: number): void {
    this.pedal = value;
    this.send({ type: 'setPedal', payload: { value } });
  }

  setAudio(audio: AudioSettings): void {
    const volume = Math.min(Math.max(audio.volume, 0), 1);
    this.update({ audio: { volume, mute: audio.mute } });
    this.send({ type: 'setAudio', payload: { volume, mute: audio.mute } });
  }

  startSweep(request: StartSweepPayload): void {
    this.sweepTune = this.describeTune();
    this.send({ type: 'startSweep', payload: request });
  }

  /** Roller run in one gear (iteration 10); the result arrives as a dynoResult of kind roller. */
  startRollerRun(gear: number): void {
    this.sweepTune = this.describeTune();
    this.send({ type: 'startRollerRun', payload: { gear } });
  }

  /** Sequential shift relative to the gear simcore reports (0 = neutral .. top gear). */
  shiftBy(delta: number): void {
    const gear = this.state?.gear;
    if (gear === undefined || gear === null) {
      return;
    }
    const target = gear + delta;
    if (target < 0 || target > (this.snapshot.hello?.engine.gears ?? DEFAULT_GEARS)) {
      return;
    }
    this.send({ type: 'shift', payload: { gear: target } });
  }

  /** Presses or releases the clutch pedal; repeated calls with the same value send nothing. */
  setClutch(pressed: boolean): void {
    if (this.snapshot.clutchPressed === pressed) {
      return;
    }
    this.update({ clutchPressed: pressed });
    this.send({ type: 'setClutch', payload: { pressed } });
  }

  /** Restarts the engine, cold or at running temperature; the gearbox goes to neutral. */
  startEngine(cold: boolean): void {
    this.send({ type: 'startEngine', payload: { cold } });
  }

  /** Presses (full brake) or releases the brake pedal; repeated calls send nothing. */
  setBrake(pressed: boolean): void {
    if (this.snapshot.brakePressed === pressed) {
      return;
    }
    this.update({ brakePressed: pressed });
    this.send({ type: 'setBrake', payload: { value: pressed ? 1 : 0 } });
  }

  stopSweep(): void {
    this.send({ type: 'stopSweep', payload: {} });
  }

  /**
   * Applies cell changes locally right away (optimistic update, so editing feels instant),
   * sends them to the simulation and records them for undo.
   */
  editTable(tableId: TableId, changes: readonly CellValue[]): void {
    const table = this.snapshot.tables.get(tableId);
    if (table === undefined || changes.length === 0) {
      return;
    }
    const before = readCells(table, changes);
    this.history.record([{ tableId, before, after: [...changes] }]);
    this.applyAndSend(tableId, changes);
  }

  /**
   * Like editTable, but computes the changes from the store's current table. Event handlers use
   * this, so several key presses in a row never work on a stale copy from the last render.
   */
  editTableWith(tableId: TableId, compute: (table: TableData) => readonly CellValue[]): void {
    const table = this.snapshot.tables.get(tableId);
    if (table !== undefined) {
      this.editTable(tableId, compute(table));
    }
  }

  /**
   * Changes the overrun settings (optimistic, like table edits); simcore confirms by
   * broadcasting overrunSettings, or rejects with an error and the store asks again.
   */
  setOverrun(settings: OverrunSettings): void {
    this.update({ overrun: settings });
    this.send({ type: 'setOverrunSettings', payload: settings });
  }

  /** Changes the launch settings, optimistic like setOverrun. */
  setLaunch(settings: LaunchSettings): void {
    this.update({ launch: settings });
    this.send({ type: 'setLaunchSettings', payload: settings });
  }

  /** Changes boost controller and blow-off valve, optimistic like setOverrun. */
  setBoost(settings: BoostSettings): void {
    this.update({ boost: settings });
    this.send({ type: 'setBoostSettings', payload: settings });
  }

  /** Changes fuel and knock control, optimistic like setOverrun. */
  setKnock(settings: KnockSettings): void {
    this.update({ knock: settings });
    this.send({ type: 'setKnockSettings', payload: settings });
  }

  /** Fits another exhaust manifold or changes the pulse model, optimistic like setOverrun. */
  setExhaust(settings: ExhaustSettings): void {
    const { exhaust } = this.snapshot;
    if (exhaust === null) {
      return; // simcore is too old or not connected yet
    }
    this.update({ exhaust: { ...exhaust, ...settings } });
    this.send({ type: 'setExhaustSettings', payload: settings });
  }

  /** Fits another supercharger pulley, optimistic like setOverrun. */
  setSupercharger(settings: SuperchargerSettings): void {
    this.update({ supercharger: settings });
    this.send({ type: 'setSuperchargerSettings', payload: settings });
  }

  /** Asks simcore to run another engine; it answers with a new hello. */
  loadEngine(id: string): void {
    if (id === this.snapshot.hello?.engine.id) {
      return;
    }
    this.update({ engineLoading: id });
    this.send({ type: 'loadEngine', payload: { id } });
  }

  /** Presses or releases the launch button; repeated calls with the same value send nothing. */
  setLaunchSwitch(held: boolean): void {
    if (this.snapshot.launchSwitch === held) {
      return;
    }
    this.update({ launchSwitch: held });
    this.send({ type: 'setLaunchSwitch', payload: { held } });
  }

  /** The editable tables (and ECU settings) as a tune file, or null while unknown. */
  exportTune(savedAt: Date): TuneFile | null {
    const engine = this.snapshot.hello?.engine.id;
    if (engine === undefined || this.snapshot.tables.size === 0) {
      return null;
    }
    const { overrun, launch, boost, knock, supercharger, exhaust } = this.snapshot;
    return createTuneFile(engine, this.snapshot.tables.values(), savedAt, {
      ...(overrun === null ? {} : { overrun }),
      ...(launch === null ? {} : { launch }),
      ...(boost === null ? {} : { boost }),
      ...(knock === null ? {} : { knock }),
      ...(supercharger === null ? {} : { supercharger }),
      ...(exhaust === null
        ? {}
        : {
            exhaust: {
              primaryLength_m: exhaust.primaryLength_m,
              pulseModel: exhaust.pulseModel,
              catalyst: exhaust.catalyst,
              frontSilencer: exhaust.frontSilencer,
              rearMuffler: exhaust.rearMuffler,
            },
          }),
    });
  }

  /**
   * Loads a tune file: validates everything first (throws TuneFileError), then sends the
   * differing cells as one undo step. Returns the number of changed cells.
   */
  importTune(text: string): number {
    const engine = this.snapshot.hello?.engine.id;
    if (engine === undefined) {
      throw new Error('no engine connected');
    }
    const tune = parseTuneFile(text);
    const changes = tuneChanges(tune, engine, this.snapshot.tables);
    this.applyStep(changes);
    if (tune.overrun !== undefined) {
      this.setOverrun(tune.overrun); // settings are not part of the undo history
    }
    if (tune.launch !== undefined) {
      this.setLaunch(tune.launch);
    }
    if (tune.boost !== undefined) {
      this.setBoost(tune.boost);
    }
    if (tune.knock !== undefined) {
      this.setKnock(tune.knock);
    }
    if (tune.supercharger !== undefined) {
      this.setSupercharger(tune.supercharger);
    }
    if (tune.exhaust !== undefined) {
      this.setExhaust({ ...STOCK_EXHAUST_SYSTEM, ...tune.exhaust });
    }
    return changes.reduce((sum, change) => sum + change.cells.length, 0);
  }

  /**
   * Restores tables (one undo step) and ECU settings as they came from the simulation.
   */
  revertToOriginal(): void {
    const changes = [...this.snapshot.tables.values()].flatMap((table) => {
      const original = this.snapshot.originalTables.get(table.id);
      return original === undefined || !table.editable
        ? []
        : [{ tableId: table.id, cells: differingCells(original, table) }];
    });
    this.applyStep(changes.filter((change) => change.cells.length > 0));
    if (this.snapshot.originalOverrun !== null) {
      this.setOverrun(this.snapshot.originalOverrun);
    }
    if (this.snapshot.originalLaunch !== null) {
      this.setLaunch(this.snapshot.originalLaunch);
    }
    if (this.snapshot.originalBoost !== null) {
      this.setBoost(this.snapshot.originalBoost);
    }
    if (this.snapshot.originalKnock !== null) {
      this.setKnock(this.snapshot.originalKnock);
    }
    if (this.snapshot.originalSupercharger !== null) {
      this.setSupercharger(this.snapshot.originalSupercharger);
    }
    if (this.snapshot.exhaust !== null) {
      this.setExhaust({
        primaryLength_m: this.snapshot.exhaust.stockPrimaryLength_m,
        pulseModel: this.snapshot.exhaust.pulseModel, // a matter of taste, not of the tune
        ...STOCK_EXHAUST_SYSTEM,
      });
    }
  }

  undo(): void {
    this.replay(this.history.undo(), 'before');
  }

  redo(): void {
    this.replay(this.history.redo(), 'after');
  }

  toggleRunVisible(runId: number): void {
    this.update({ runs: toggleRun(this.snapshot.runs, runId) });
  }

  deleteRun(runId: number): void {
    this.update({ runs: removeRun(this.snapshot.runs, runId) });
  }

  notify(tone: Toast['tone'], text: string): void {
    this.update({ toast: { tone, text } });
  }

  dismissToast(): void {
    this.update({ toast: null });
  }

  // --- incoming messages -----------------------------------------------------------------

  private handleStatus(status: ConnectionStatus): void {
    if (status !== 'connected') {
      // Nothing is known about the simulation until the next hello; gauges fall back to zero.
      this.state = null;
      this.pending.clear();
      this.update({ status, sweep: IDLE_SWEEP, engineLoading: null });
      return;
    }
    this.update({ status });
  }

  private handle(message: ServerMessage): void {
    const request = message.id === undefined ? undefined : this.pending.get(message.id);
    if (message.id !== undefined) {
      this.pending.delete(message.id);
    }
    switch (message.type) {
      case 'hello':
        this.handleHello(message.payload);
        return;
      case 'state':
        this.handleState(message.payload);
        return;
      case 'table':
        this.handleTable(message.payload);
        return;
      case 'dynoProgress':
        this.update({ sweep: { active: true, ...message.payload } });
        return;
      case 'dynoResult':
        this.handleDynoResult(message.payload);
        return;
      case 'error':
        this.handleError(message.payload.message, request);
        return;
      case 'overrunSettings':
        this.update({
          overrun: message.payload,
          originalOverrun: this.snapshot.originalOverrun ?? message.payload,
        });
        return;
      case 'launchSettings':
        this.update({
          launch: message.payload,
          originalLaunch: this.snapshot.originalLaunch ?? message.payload,
        });
        return;
      case 'boostSettings':
        this.update({
          boost: message.payload,
          originalBoost: this.snapshot.originalBoost ?? message.payload,
        });
        return;
      case 'knockSettings':
        this.update({
          knock: message.payload,
          originalKnock: this.snapshot.originalKnock ?? message.payload,
        });
        return;
      case 'superchargerSettings':
        this.update({
          supercharger: message.payload,
          originalSupercharger: this.snapshot.originalSupercharger ?? message.payload,
        });
        return;
      case 'exhaustSettings':
        this.update({ exhaust: message.payload });
        return;
      case 'ack':
        return;
    }
  }

  /**
   * After every (re)connect the simulation is the source of truth: fetch all tables again and
   * repeat the pedal and the sound settings, which may have been lost while disconnected.
   */
  private handleHello(hello: HelloPayload): void {
    const engineChanged = this.snapshot.hello?.engine.id !== hello.engine.id;
    if (engineChanged) {
      // Tables and settings belong to the engine; dyno runs stay, to compare engines.
      this.history.clear();
      this.update({ tables: new Map(), originalTables: new Map(), ...UNKNOWN_SETTINGS });
    }
    this.update({ hello, engineLoading: null, sweep: IDLE_SWEEP });
    for (const table of hello.tables) {
      this.send({ type: 'getTable', payload: { id: table.id } });
    }
    this.send({ type: 'setPedal', payload: { value: this.pedal } });
    this.send({ type: 'setAudio', payload: this.snapshot.audio });
    this.send({ type: 'getOverrunSettings', payload: {} });
    this.send({ type: 'getLaunchSettings', payload: {} });
    this.send({ type: 'getBoostSettings', payload: {} });
    this.send({ type: 'getKnockSettings', payload: {} });
    this.send({ type: 'getExhaustSettings', payload: {} });
    if (superchargerName(hello.engine.charging) !== null) {
      this.send({ type: 'getSuperchargerSettings', payload: {} });
    }
    // A held button may have been released while disconnected: start released (safe).
    this.update({ launchSwitch: false, clutchPressed: false, brakePressed: false });
    this.send({ type: 'setLaunchSwitch', payload: { held: false } });
    this.send({ type: 'setClutch', payload: { pressed: false } });
    this.send({ type: 'setBrake', payload: { value: 0 } });
  }

  /** A rejected table edit leaves the optimistic local copy wrong, so fetch the real table. */
  private handleError(message: string, request: PendingRequest | undefined): void {
    this.notify('error', message);
    if (request?.type === 'setTableCells' && request.tableId !== undefined) {
      this.send({ type: 'getTable', payload: { id: request.tableId } });
    }
    if (request?.type === 'setOverrunSettings') {
      this.send({ type: 'getOverrunSettings', payload: {} });
    }
    if (request?.type === 'setBoostSettings') {
      this.send({ type: 'getBoostSettings', payload: {} });
    }
    if (request?.type === 'setKnockSettings') {
      this.send({ type: 'getKnockSettings', payload: {} });
    }
    if (request?.type === 'setExhaustSettings') {
      this.send({ type: 'getExhaustSettings', payload: {} });
    }
    if (request?.type === 'setSuperchargerSettings') {
      this.send({ type: 'getSuperchargerSettings', payload: {} });
    }
    if (request?.type === 'loadEngine') {
      this.update({ engineLoading: null });
    }
    if (request?.type === 'setLaunchSettings') {
      this.send({ type: 'getLaunchSettings', payload: {} });
    }
  }

  private handleState(state: EngineState): void {
    this.state = state;
    const mode = this.snapshot.engineMode;
    if (mode.dynoMode !== state.dynoMode || mode.cutActive !== state.cutActive) {
      this.update({ engineMode: { dynoMode: state.dynoMode, cutActive: state.cutActive } });
    }
    // A roller run behaves like a sweep in the UI: progress, then a dyno result.
    const running = state.dynoMode !== 'free';
    const sweepEnded = this.snapshot.sweep.active && !running;
    const sweepStarted = !this.snapshot.sweep.active && running;
    if (sweepEnded) {
      this.update({ sweep: IDLE_SWEEP });
    } else if (sweepStarted) {
      this.update({ sweep: { active: true, progress: state.sweepProgress, rpm: state.rpm } });
    }
  }

  private handleTable(table: TableData): void {
    const originals = this.snapshot.originalTables;
    this.update({
      tables: new Map(this.snapshot.tables).set(table.id, table),
      originalTables: originals.has(table.id) ? originals : new Map(originals).set(table.id, table),
    });
  }

  private handleDynoResult(result: DynoResultPayload): void {
    const runNumber = this.nextRunNumber++;
    const note = this.sweepTune ?? this.describeTune();
    this.sweepTune = null;
    const runs = addRun(
      this.snapshot.runs,
      runNumber,
      result,
      note,
      this.snapshot.hello?.engine.name,
    );
    const last = runs.at(-1);
    if (last !== undefined && result.kind === 'roller' && result.gear !== null) {
      last.label = `${last.label} · roller ${ordinal(result.gear)}`;
    }
    this.update({ runs, sweep: IDLE_SWEEP });
  }

  // --- helpers ---------------------------------------------------------------------------

  private describeTune(): string {
    return describeDifferences(tuneDifferences(this.snapshot.tables, this.snapshot.originalTables));
  }

  /** Records several table changes as one undo step and sends them. */
  private applyStep(changes: readonly { tableId: TableId; cells: CellValue[] }[]): void {
    const step = changes.flatMap(({ tableId, cells }) => {
      const table = this.snapshot.tables.get(tableId);
      return table === undefined
        ? []
        : [{ tableId, before: readCells(table, cells), after: cells }];
    });
    this.history.record(step);
    this.replay(step, 'after');
  }

  private replay(step: EditStep | undefined, side: 'before' | 'after'): void {
    for (const edit of step ?? []) {
      this.applyAndSend(edit.tableId, edit[side]);
    }
  }

  private applyAndSend(tableId: TableId, cells: readonly CellValue[]): void {
    const table = this.snapshot.tables.get(tableId);
    if (table === undefined) {
      return;
    }
    this.update({ tables: new Map(this.snapshot.tables).set(tableId, applyCells(table, cells)) });
    this.send({ type: 'setTableCells', payload: { id: tableId, cells: [...cells] } });
  }

  private send(message: DistributiveOmit<ClientMessage, 'v' | 'id'>): void {
    const id = String(this.nextRequestId++);
    const tableId =
      message.type === 'setTableCells' || message.type === 'getTable'
        ? message.payload.id
        : undefined;
    this.pending.set(id, { type: message.type, tableId });
    this.source.send({ ...message, v: PROTOCOL_VERSION, id });
  }

  private update(changes: Partial<SimSnapshot>): void {
    this.snapshot = {
      ...this.snapshot,
      ...changes,
      canUndo: this.history.canUndo,
      canRedo: this.history.canRedo,
    };
    for (const listener of this.listeners) {
      listener();
    }
  }
}

/** Omit that keeps a union a union (plain Omit would merge all message types into one). */
type DistributiveOmit<T, K extends PropertyKey> = T extends unknown ? Omit<T, K> : never;
