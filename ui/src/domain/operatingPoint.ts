import type { EngineState, TableData } from '../protocol/messages.ts';
import { AMBIENT_PRESSURE_KPA } from './units.ts';

const PERCENT = 100;

/** Where the engine runs right now on each axis a table can have, in the axis' unit. */
const AXIS_READERS: Readonly<Record<string, (state: EngineState) => number | null | undefined>> = {
  rpm: (state) => state.rpm,
  map: (state) => state.map_kPa,
  pedal: (state) => state.pedal * PERCENT,
  iat: (state) => state.iat_C,
  // The table uses absolute pressure, the state reports boost relative to ambient.
  boostTarget: (state) =>
    state.boostTarget_kPa === undefined || state.boostTarget_kPa === null
      ? null
      : state.boostTarget_kPa + AMBIENT_PRESSURE_KPA,
};

/**
 * The live cursor on a table, or null if the state does not contain one of its axes. The axis
 * names come from shared/tables/<engine>/*.json.
 */
export function tablePosition(
  table: TableData,
  state: EngineState,
): { x: number; y: number } | null {
  const x = AXIS_READERS[table.xAxis.name]?.(state);
  const y = AXIS_READERS[table.yAxis.name]?.(state);
  return x === undefined || x === null || y === undefined || y === null ? null : { x, y };
}

const AXIS_LABELS: Readonly<Record<string, string>> = {
  map: 'MAP',
  iat: 'IAT',
  boostTarget: 'boost target',
};

/** "rpm × MAP", for the panel subtitles. */
export function axesLabel(table: TableData): string {
  const label = (name: string): string => AXIS_LABELS[name] ?? name;
  return `${label(table.xAxis.name)} × ${label(table.yAxis.name)}`;
}
