/** Number and value formatting shared by fields, readouts and live values. Fixed decimals keep widths stable. */
import type { PortValue } from '../protocol/messages';

export function clamp(value: number, min?: number, max?: number): number {
  let out = value;
  if (min !== undefined) out = Math.max(min, out);
  if (max !== undefined) out = Math.min(max, out);
  return out;
}

/** Decimals needed to show multiples of `step` exactly (0.05 → 2, 1 → 0). */
export function decimalsFor(step: number): number {
  if (!Number.isFinite(step) || step >= 1) return 0;
  const text = String(step);
  const exp = /e-(\d+)$/.exec(text);
  if (exp) return Number(exp[1]);
  return text.split('.')[1]?.length ?? 0;
}

/** Formats with fixed decimals and a thin space as thousands separator (18 400). */
export function formatNumber(value: number, decimals = 0): string {
  if (!Number.isFinite(value)) return '--';
  const fixed = Math.abs(value).toFixed(decimals);
  const [int, frac] = fixed.split('.');
  const grouped = int!.length > 4 ? int!.replace(/\B(?=(\d{3})+(?!\d))/g, ' ') : int!;
  const sign = value < 0 && Number(fixed) !== 0 ? '−' : '';
  return sign + grouped + (frac ? '.' + frac : '');
}

/** A live port value as text: numbers with fixed decimals, bools as ON/OFF, invalid as "--". */
export function formatPortValue(value: PortValue | undefined, decimals = 1): string {
  if (value === null || value === undefined) return '--';
  if (typeof value === 'boolean') return value ? 'ON' : 'OFF';
  if (typeof value === 'number') return formatNumber(value, decimals);
  return value;
}

/** "2 kB", "31 kB", "1.2 MB". */
export function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${Math.round(bytes / 1024)} kB`;
  return `${(bytes / 1024 / 1024).toFixed(1)} MB`;
}

/** "12:04:31" for activity and log lines. */
export function formatClock(at: number): string {
  return new Date(at).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit', hour12: false });
}
