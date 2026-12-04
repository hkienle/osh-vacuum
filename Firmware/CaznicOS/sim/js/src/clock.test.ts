import { describe, expect, it } from 'vitest';
import { SlotClock } from './clock';

describe('slot clock', () => {
  it('runs one slot per slot length at real time and keeps the remainder', () => {
    const clock = new SlotClock(5, 40, 0);
    expect(clock.take(12, 1)).toBe(2);
    expect(clock.take(15, 1)).toBe(1);
  });

  it('scales with the speed and stops at zero', () => {
    const clock = new SlotClock(5, 40, 0);
    expect(clock.take(10, 4)).toBe(8);
    expect(clock.take(1000, 0)).toBe(0);
  });

  it('skips ahead when it fell far behind', () => {
    const clock = new SlotClock(5, 40, 0);
    expect(clock.take(10_000, 1)).toBe(40);
    expect(clock.take(10_005, 1)).toBe(1);
  });

  it('ignores a clock that went backwards', () => {
    const clock = new SlotClock(5, 40, 100);
    expect(clock.take(50, 1)).toBe(0);
    expect(clock.take(60, 1)).toBe(2);
  });
});
