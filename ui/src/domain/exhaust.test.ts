import { describe, expect, it } from 'vitest';

import { isSameExhaustSystem, OPEN_EXHAUST_SYSTEM, STOCK_EXHAUST_SYSTEM } from './exhaust.ts';

describe('isSameExhaustSystem', () => {
  it('compares every part', () => {
    expect(isSameExhaustSystem(STOCK_EXHAUST_SYSTEM, { ...STOCK_EXHAUST_SYSTEM })).toBe(true);
    expect(isSameExhaustSystem(STOCK_EXHAUST_SYSTEM, OPEN_EXHAUST_SYSTEM)).toBe(false);
    expect(
      isSameExhaustSystem(STOCK_EXHAUST_SYSTEM, { ...STOCK_EXHAUST_SYSTEM, frontSilencer: true }),
    ).toBe(false);
  });
});
