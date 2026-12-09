/**
 * The device's charge estimate from the `sys` frame (PROTOCOL.md "System frame", `bat.soc` and `bat.cells`). The
 * firmware computes it once, from the resting voltage, held while the motor draws a high current; the app only shows
 * it, so the header, the dashboard and a graph's Battery node agree. Firmware without `soc` gives no estimate.
 */
import type { SysFrame } from '../protocol/messages';

export interface BatteryEstimate {
  cells: number;
  /** 0–1 */
  fraction: number;
}

export function batteryEstimate(bat: SysFrame['bat']): BatteryEstimate | null {
  if (!bat || bat.src !== 'bat' || typeof bat.soc !== 'number' || !Number.isFinite(bat.soc) || !bat.cells) return null;
  return { cells: bat.cells, fraction: Math.min(1, Math.max(0, bat.soc / 100)) };
}
