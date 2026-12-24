import { describe, expect, it } from 'vitest';

import type { EngineState, TableData } from '../protocol/messages.ts';
import { axesLabel, tablePosition } from './operatingPoint.ts';

function table(x: string, y: string): TableData {
  const axis = (name: string) => ({ name, unit: '', bins: [0, 1] });
  return {
    id: 't',
    name: 't',
    unit: '',
    editable: true,
    xAxis: axis(x),
    yAxis: axis(y),
    min: 0,
    max: 1,
    values: [
      [0, 0],
      [0, 0],
    ],
  };
}

const state = {
  rpm: 3000,
  map_kPa: 150,
  pedal: 0.8,
  iat_C: 45,
  boostTarget_kPa: 75,
} as EngineState;

describe('live position on a table', () => {
  it('reads the axes the table really has', () => {
    expect(tablePosition(table('rpm', 'map'), state)).toEqual({ x: 3000, y: 150 });
    expect(tablePosition(table('rpm', 'pedal'), state)).toEqual({ x: 3000, y: 80 });
    expect(tablePosition(table('iat', 'map'), state)).toEqual({ x: 45, y: 150 });
  });

  it('converts the boost target to absolute pressure', () => {
    expect(tablePosition(table('rpm', 'boostTarget'), state)?.y).toBeCloseTo(176.325);
  });

  it('has no position for unknown axes or missing values', () => {
    expect(tablePosition(table('rpm', 'ethanol'), state)).toBeNull();
    const naturallyAspirated = { ...state, boostTarget_kPa: null };
    expect(tablePosition(table('rpm', 'boostTarget'), naturallyAspirated)).toBeNull();
  });

  it('names the axes for people', () => {
    expect(axesLabel(table('rpm', 'map'))).toBe('rpm × MAP');
    expect(axesLabel(table('iat', 'map'))).toBe('IAT × MAP');
  });
});
