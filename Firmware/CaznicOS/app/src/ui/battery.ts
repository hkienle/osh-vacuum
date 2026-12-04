/**
 * A rough state-of-charge estimate from the pack voltage, for display only (the firmware protects on voltage, not on
 * this number). Li-ion resting curve, linear between a few points per cell.
 */
const CURVE: [volts: number, fraction: number][] = [
  [3.0, 0],
  [3.45, 0.1],
  [3.68, 0.4],
  [3.85, 0.7],
  [4.0, 0.88],
  [4.2, 1],
];

export interface BatteryEstimate {
  cells: number;
  fraction: number;
}

/** `cells` from the device settings ("auto" or a number). Returns null below 2.5 V (USB power only). */
export function batteryEstimate(volts: number, cells: number | 'auto' | undefined, cellMinV = 3.0): BatteryEstimate | null {
  if (!Number.isFinite(volts) || volts < 2.5) return null;
  const n = typeof cells === 'number' ? cells : Math.max(1, Math.round(volts / 3.8));
  const perCell = volts / n;
  const floor = Math.max(cellMinV, CURVE[0]![0]);
  return { cells: n, fraction: perCell <= floor ? 0 : interpolate(perCell) };
}

function interpolate(v: number): number {
  for (let i = 1; i < CURVE.length; i++) {
    const [v1, f1] = CURVE[i]!;
    const [v0, f0] = CURVE[i - 1]!;
    if (v <= v1) return f0 + ((v - v0) / (v1 - v0)) * (f1 - f0);
  }
  return 1;
}
