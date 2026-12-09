import { describe, expect, it } from 'vitest';
import { batteryEstimate } from './battery';

describe('batteryEstimate', () => {
  it('shows the firmware charge and cell count', () => {
    expect(batteryEstimate({ v: 23.5, i: 9, src: 'bat', soc: 72.5, cells: 6 })).toEqual({ cells: 6, fraction: 0.725 });
  });

  it('has none on USB, before the cell count is known, or from firmware without soc', () => {
    expect(batteryEstimate(undefined)).toBeNull();
    expect(batteryEstimate({ v: 0.1, i: 0, src: 'usb' })).toBeNull();
    expect(batteryEstimate({ v: 24, i: 0, src: 'bat', soc: null })).toBeNull();
    expect(batteryEstimate({ v: 24, i: 0, src: 'bat' })).toBeNull();
  });
});
