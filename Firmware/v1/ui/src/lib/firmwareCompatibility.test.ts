import { describe, expect, it } from 'vitest';
import {
  compareSemver,
  getFirmwareCompatibility,
  getFirmwareVersionFromMessage,
  isFirmwareVersionCompatible,
  MIN_FIRMWARE_VERSION,
} from './firmwareCompatibility';

describe('firmwareCompatibility', () => {
  it('compares semantic versions', () => {
    expect(compareSemver('1.1.0', '1.0.9')).toBeGreaterThan(0);
    expect(compareSemver('1.0.0', MIN_FIRMWARE_VERSION)).toBeLessThan(0);
    expect(compareSemver('1.1.0', MIN_FIRMWARE_VERSION)).toBe(0);
  });

  it('reads firmware_version from telemetry or settings payload', () => {
    expect(getFirmwareVersionFromMessage({ firmware_version: '1.1.0' })).toBe('1.1.0');
    expect(getFirmwareVersionFromMessage({ settings: { firmware_version: '1.2.0' } })).toBe('1.2.0');
    expect(getFirmwareVersionFromMessage({ speed: 40 })).toBeNull();
  });

  it('flags missing or old firmware as incompatible', () => {
    expect(isFirmwareVersionCompatible(undefined)).toBe(false);
    expect(isFirmwareVersionCompatible('1.0.0')).toBe(false);
    expect(isFirmwareVersionCompatible('1.1.0')).toBe(true);

    expect(getFirmwareCompatibility({ firmware_version: '1.0.0' })).toEqual({
      status: 'incompatible',
      version: '1.0.0',
      required: MIN_FIRMWARE_VERSION,
    });
    expect(getFirmwareCompatibility({ firmware_version: '1.1.0' })).toEqual({
      status: 'compatible',
      version: '1.1.0',
    });
    expect(getFirmwareCompatibility({ speed: 1 })).toEqual({ status: 'unknown' });
  });
});
