import { describe, expect, it } from 'vitest';

import { superchargerName } from './charging.ts';

describe('superchargerName', () => {
  it('names the belt-driven kinds only', () => {
    expect(superchargerName('roots')).toBe('Roots blower');
    expect(superchargerName('centrifugal')).toBe('Centrifugal supercharger');
    expect(superchargerName('turbo')).toBeNull();
    expect(superchargerName('none')).toBeNull();
    expect(superchargerName(undefined)).toBeNull();
  });
});
