import type { TransportKind } from '@/types/deviceTransport';
import { getStoredIP } from '@/hooks/useDeviceConnection';

export const SETUP_WIZARD_STORAGE_KEY = 'oshvac_setup_wizard_devices';

/** Setting keys configured by the hardware setup wizard. */
export const SETUP_WIZARD_KEYS = ['mtr_type', 'btn_rev', 'led_rev', 'bat_cells'] as const;

export type SetupWizardSettingKey = (typeof SETUP_WIZARD_KEYS)[number];

/** Applied to the vacuum immediately during setup so you can test buttons / LEDs / motor driver. */
export const SETUP_LIVE_PREVIEW_KEYS = ['mtr_type', 'btn_rev', 'led_rev'] as const;

export type SetupLivePreviewKey = (typeof SETUP_LIVE_PREVIEW_KEYS)[number];

function readCompletedDevices(): Set<string> {
  if (typeof window === 'undefined') {
    return new Set();
  }
  try {
    const raw = localStorage.getItem(SETUP_WIZARD_STORAGE_KEY);
    if (!raw) {
      return new Set();
    }
    const parsed = JSON.parse(raw) as unknown;
    if (!Array.isArray(parsed)) {
      return new Set();
    }
    return new Set(parsed.filter((id): id is string => typeof id === 'string'));
  } catch {
    return new Set();
  }
}

function writeCompletedDevices(ids: Set<string>): void {
  localStorage.setItem(SETUP_WIZARD_STORAGE_KEY, JSON.stringify([...ids]));
}

/** Stable per-connection target for remembering setup completion. */
export function getSetupDeviceKey(transport: TransportKind): string {
  if (transport === 'wifi') {
    const host = getStoredIP().trim();
    return host ? `wifi:${host}` : 'wifi:unknown';
  }
  return 'ble:paired';
}

export function hasCompletedSetup(deviceKey: string): boolean {
  return readCompletedDevices().has(deviceKey);
}

export function markSetupCompleted(deviceKey: string): void {
  const ids = readCompletedDevices();
  ids.add(deviceKey);
  writeCompletedDevices(ids);
}

export function clearSetupCompleted(deviceKey: string): void {
  const ids = readCompletedDevices();
  ids.delete(deviceKey);
  writeCompletedDevices(ids);
}
