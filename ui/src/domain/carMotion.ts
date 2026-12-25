import type { EngineState } from '../protocol/messages.ts';

/** How the 3D car moves; pure functions, so the scene itself stays thin. */

const KMH_PER_M_S = 3.6;
/**
 * A screen shows about 60 pictures per second: a real wheel at 100 km/h would seem to stand
 * still or turn backwards (the wagon-wheel effect). The shown speed approaches this limit.
 */
const MAX_SHOWN_WHEEL_SPEED_RAD_S = 25;

/** Wheel speed to draw, always increasing with the real speed but never too fast to see. */
export function shownWheelSpeed_rad_s(vehicleSpeed_kmh: number, wheelRadius_m: number): number {
  const real_rad_s = vehicleSpeed_kmh / KMH_PER_M_S / wheelRadius_m;
  return MAX_SHOWN_WHEEL_SPEED_RAD_S * Math.tanh(real_rad_s / MAX_SHOWN_WHEEL_SPEED_RAD_S);
}

const FULL_SQUAT_TORQUE_NM = 5000;
const MAX_SQUAT_RAD = 0.035;
const MAX_DIVE_RAD = 0.02;

/** Body pitch: positive = nose up. Drive torque makes the rear squat, the brake dips the nose. */
export function bodyPitch_rad(wheelTorque_Nm: number, brake: number, speed_kmh: number): number {
  const squat = MAX_SQUAT_RAD * clampUnit(wheelTorque_Nm / FULL_SQUAT_TORQUE_NM);
  const dive = speed_kmh > 1 ? MAX_DIVE_RAD * clampUnit(brake) : 0;
  return squat - dive;
}

/** Below this the mixture does not ignite in the exhaust (research.md §2.10a). */
const FLAME_MIN_CATALYST_C = 480;

/** True while unburnt mixture burns in the hot exhaust: 2-step, flat shift or pops in overrun. */
export function flamesVisible(state: EngineState): boolean {
  const burning = (state.sparkCut ?? false) || (state.overrunFueling ?? false);
  return burning && (state.catalyst_C ?? 0) > FLAME_MIN_CATALYST_C;
}

function clampUnit(value: number): number {
  return Math.min(Math.max(value, -1), 1);
}
