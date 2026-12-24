/** Kinds of charging as announced in `hello.engine.charging` (docs/interface.md). */
const SUPERCHARGER_NAMES: Readonly<Record<string, string>> = {
  roots: 'Roots blower',
  screw: 'Twin-screw blower',
  centrifugal: 'Centrifugal supercharger',
};

/** Display name of a belt-driven supercharger, null for a turbo or no charging at all. */
export function superchargerName(charging: string | undefined): string | null {
  return charging === undefined ? null : (SUPERCHARGER_NAMES[charging] ?? null);
}

/** Pulley ratios that simcore accepts (core/src/domain/boost/supercharger.hpp). */
export const MIN_BELT_RATIO = 1;
export const MAX_BELT_RATIO = 3.5;
