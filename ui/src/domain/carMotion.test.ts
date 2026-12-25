import { describe, expect, it } from 'vitest';

import type { EngineState } from '../protocol/messages.ts';
import { bodyPitch_rad, flamesVisible, shownWheelSpeed_rad_s } from './carMotion.ts';

const WHEEL_RADIUS_M = 0.32;

describe('shownWheelSpeed_rad_s', () => {
  it('is the real speed when rolling slowly', () => {
    expect(shownWheelSpeed_rad_s(0, WHEEL_RADIUS_M)).toBe(0);
    expect(shownWheelSpeed_rad_s(3.6, WHEEL_RADIUS_M)).toBeCloseTo(1 / WHEEL_RADIUS_M, 1);
  });

  it('keeps rising but never gets too fast to see', () => {
    const at50 = shownWheelSpeed_rad_s(50, WHEEL_RADIUS_M);
    const at100 = shownWheelSpeed_rad_s(100, WHEEL_RADIUS_M);
    expect(at100).toBeGreaterThan(at50);
    expect(shownWheelSpeed_rad_s(300, WHEEL_RADIUS_M)).toBeLessThanOrEqual(25);
  });
});

describe('bodyPitch_rad', () => {
  it('squats under drive torque and dives under the brake', () => {
    expect(bodyPitch_rad(3000, 0, 40)).toBeGreaterThan(0);
    expect(bodyPitch_rad(0, 1, 40)).toBeLessThan(0);
    expect(bodyPitch_rad(0, 1, 0)).toBe(0); // standing: the brake moves nothing
    expect(bodyPitch_rad(1e6, 0, 40)).toBeCloseTo(0.035);
  });
});

describe('flamesVisible', () => {
  const state = (partial: Partial<EngineState>) => partial as EngineState;

  it('needs unburnt mixture and a hot catalyst', () => {
    expect(flamesVisible(state({ sparkCut: true, catalyst_C: 700 }))).toBe(true);
    expect(flamesVisible(state({ overrunFueling: true, catalyst_C: 700 }))).toBe(true);
    expect(flamesVisible(state({ sparkCut: true, catalyst_C: 300 }))).toBe(false);
    expect(flamesVisible(state({ catalyst_C: 700 }))).toBe(false);
  });
});
