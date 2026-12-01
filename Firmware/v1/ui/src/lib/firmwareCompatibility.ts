import type { DeviceMessage } from '@/types/deviceTransport';

/**
 * Minimum vacuum firmware for this Web UI (setup wizard, led_preview, BLE reconnect fixes).
 * Bump when the app depends on new device commands or protocol fields.
 */
export const MIN_FIRMWARE_VERSION = '1.1.0';

export type FirmwareCompatibility =
  | { status: 'unknown' }
  | { status: 'compatible'; version: string }
  | { status: 'incompatible'; version: string | null; required: string };

export function parseSemver(version: string): [number, number, number] | null {
  const match = version.trim().match(/^(\d+)\.(\d+)\.(\d+)/);
  if (!match) {
    return null;
  }
  return [Number(match[1]), Number(match[2]), Number(match[3])];
}

/** Negative if a < b, zero if equal, positive if a > b. */
export function compareSemver(a: string, b: string): number | null {
  const pa = parseSemver(a);
  const pb = parseSemver(b);
  if (!pa || !pb) {
    return null;
  }
  for (let i = 0; i < 3; i += 1) {
    if (pa[i] !== pb[i]) {
      return pa[i] - pb[i];
    }
  }
  return 0;
}

export function isFirmwareVersionCompatible(version: string | null | undefined): boolean {
  if (!version) {
    return false;
  }
  const cmp = compareSemver(version, MIN_FIRMWARE_VERSION);
  return cmp !== null && cmp >= 0;
}

export function getFirmwareVersionFromMessage(message: DeviceMessage | null | undefined): string | null {
  if (!message) {
    return null;
  }
  const top = message.firmware_version;
  if (typeof top === 'string' && top.trim()) {
    return top.trim();
  }
  const nested = (message.settings as Record<string, unknown> | undefined)?.firmware_version;
  if (typeof nested === 'string' && nested.trim()) {
    return nested.trim();
  }
  return null;
}

export function getFirmwareCompatibility(message: DeviceMessage | null | undefined): FirmwareCompatibility {
  const version = getFirmwareVersionFromMessage(message);
  if (!version) {
    return { status: 'unknown' };
  }
  if (isFirmwareVersionCompatible(version)) {
    return { status: 'compatible', version };
  }
  return { status: 'incompatible', version, required: MIN_FIRMWARE_VERSION };
}
