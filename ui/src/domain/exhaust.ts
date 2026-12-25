import type { CatalystType, ExhaustSettings, RearMufflerType } from '../protocol/messages.ts';

/** Range simcore accepts (core/src/domain/engine/exhaust_settings.hpp). */
export const MIN_PRIMARY_LENGTH_M = 0.25;
export const MAX_PRIMARY_LENGTH_M = 1.25;

export const CATALYSTS: readonly CatalystType[] = ['stock', 'sport', 'none'];
export const REAR_MUFFLERS: readonly RearMufflerType[] = ['chamber', 'absorption', 'straight'];

export type ExhaustSystem = Pick<ExhaustSettings, 'catalyst' | 'frontSilencer' | 'rearMuffler'>;

/** The reference system every engine starts with. */
export const STOCK_EXHAUST_SYSTEM: ExhaustSystem = {
  catalyst: 'stock',
  frontSilencer: false,
  rearMuffler: 'absorption',
};

export const OPEN_EXHAUST_SYSTEM: ExhaustSystem = {
  catalyst: 'none',
  frontSilencer: false,
  rearMuffler: 'straight',
};

export function isSameExhaustSystem(a: ExhaustSystem, b: ExhaustSystem): boolean {
  return (
    a.catalyst === b.catalyst &&
    a.frontSilencer === b.frontSilencer &&
    a.rearMuffler === b.rearMuffler
  );
}
