/**
 * The arithmetic of the dashboard chart, free of React and the DOM so it can be tested: nice value scales, the time
 * axis, and SVG paths from the live history with gaps where samples were invalid or missing.
 */
import { decimalsFor, formatNumber } from '../../format';

export interface Scale {
  /** Bottom and top of the plot. */
  lo: number;
  hi: number;
  /** Values of the horizontal grid lines, bottom to top. */
  ticks: number[];
  /** Decimals of the tick labels. */
  decimals: number;
}

/** A round step near `raw`: 1, 2, 2.5 or 5 times a power of ten. */
export function niceStep(raw: number): number {
  if (!Number.isFinite(raw) || raw <= 0) return 1;
  const mag = 10 ** Math.floor(Math.log10(raw));
  const norm = raw / mag;
  const nice = norm <= 1 ? 1 : norm <= 2 ? 2 : norm <= 2.5 ? 2.5 : norm <= 5 ? 5 : 10;
  return Number((nice * mag).toPrecision(6));
}

/** Multiples of `step` from `lo` to `hi`, without the float dust (0.30000000000000004). */
function multiples(lo: number, hi: number, step: number): number[] {
  const out: number[] = [];
  const first = Math.ceil(lo / step - 1e-9);
  const last = Math.floor(hi / step + 1e-9);
  for (let k = first; k <= last && out.length < 50; k++) out.push(Number((k * step).toPrecision(12)) || 0);
  return out;
}

/**
 * An automatic scale around the values from `min` to `max`: bounds rounded out to a nice step, about `count` steps
 * high. Zero is included when the values are all on one side and reach at least halfway towards it (a current of
 * 2…12 A starts at 0, a battery at 22…25 V does not). Without values (min > max) it is 0…1; a flat line gets room.
 */
export function niceScale(min: number, max: number, count = 4): Scale {
  let lo = min;
  let hi = max;
  if (!Number.isFinite(lo) || !Number.isFinite(hi) || lo > hi) {
    lo = 0;
    hi = 1;
  }
  if (lo === hi) {
    const pad = Math.abs(lo) * 0.1 || 1;
    lo -= pad;
    hi += pad;
  }
  if (lo > 0 && lo <= hi / 2) lo = 0;
  if (hi < 0 && hi >= lo / 2) hi = 0;
  const step = niceStep((hi - lo) / count);
  const bottom = Number((Math.floor(lo / step + 1e-9) * step).toPrecision(12)) || 0;
  const top = Number((Math.ceil(hi / step - 1e-9) * step).toPrecision(12)) || 0;
  return { lo: bottom, hi: top, ticks: multiples(bottom, top, step), decimals: decimalsFor(step) };
}

/** The block's own range (Scale: Fixed): exactly `min`…`max`, grid lines at the nice steps inside it. */
export function fixedScale(min: number, max: number, count = 4): Scale {
  let lo = Number.isFinite(min) ? min : 0;
  let hi = Number.isFinite(max) ? max : 100;
  if (lo > hi) [lo, hi] = [hi, lo];
  if (lo === hi) hi = lo + 1;
  const step = niceStep((hi - lo) / count);
  return { lo, hi, ticks: multiples(lo, hi, step), decimals: decimalsFor(step) };
}

/** Lowest and highest finite value of the series within the last `windowMs` before `now`; min > max when none. */
export function extent(series: readonly { t: readonly number[]; v: readonly number[] }[], now: number, windowMs: number): [number, number] {
  let min = Infinity;
  let max = -Infinity;
  const since = now - windowMs;
  for (const { t, v } of series) {
    for (let i = 0; i < v.length; i++) {
      const value = v[i]!;
      if (t[i]! < since || !Number.isFinite(value)) continue;
      if (value < min) min = value;
      if (value > max) max = value;
    }
  }
  return [min, max];
}

export interface TimeTick {
  /** Seconds before now (0 = now). */
  ago: number;
  label: string;
}

/** Labels of the time axis: "−30 s", "−20 s", "−10 s", "now" for 30 seconds; 5 s steps for 10, 15 s steps for 60. */
export function timeTicks(windowS: number): TimeTick[] {
  const step = windowS <= 10 ? 5 : windowS <= 30 ? 10 : 15;
  const out: TimeTick[] = [];
  for (let ago = windowS; ago > 0; ago -= step) out.push({ ago, label: `−${ago} s` });
  out.push({ ago: 0, label: 'now' });
  return out;
}

/** Text of a tick value: fixed decimals, the typographic minus. */
export function tickText(value: number, decimals: number): string {
  return formatNumber(value, decimals);
}

/** The plot rectangle in SVG units (pixels). */
export interface Plot {
  x: number;
  y: number;
  w: number;
  h: number;
}

export interface PathOptions {
  now: number;
  windowMs: number;
  plot: Plot;
  scale: Pick<Scale, 'lo' | 'hi'>;
  /** A pause between samples longer than this breaks the line (the stream stopped). */
  maxGapMs?: number;
}

export interface LinePath {
  /** SVG path data: one sub-path per unbroken run; a lone sample is a zero-length segment (a dot with round caps). */
  d: string;
  /** The newest drawn sample, for the marker at the end of the line; null when the line does not reach now. */
  last: { x: number; y: number } | null;
}

const round = (n: number) => Math.round(n * 10) / 10;

/**
 * The line of one series. Invalid samples (NaN) and pauses longer than `maxGapMs` leave gaps. Samples that fall into
 * the same pixel column are thinned to their first, lowest, highest and last value, so a minute at 50 Hz in a few
 * hundred pixels stays light without losing a spike.
 */
export function linePath(t: readonly number[], v: readonly number[], options: PathOptions): LinePath {
  const { now, windowMs, plot, scale, maxGapMs = 2000 } = options;
  const since = now - windowMs;
  const span = scale.hi - scale.lo || 1;
  const xOf = (time: number) => plot.x + plot.w * (1 - (now - time) / windowMs);
  const yOf = (value: number) => plot.y + plot.h * (1 - (value - scale.lo) / span);

  const parts: string[] = [];
  let run: [number, number][] = [];
  let column: [number, number][] = [];
  let columnX = NaN;
  let prevT = -Infinity;
  let last: { x: number; y: number } | null = null;

  const flushColumn = () => {
    if (column.length <= 2) run.push(...column);
    else {
      const byY = [...column].sort((a, b) => a[1] - b[1]);
      const keep = new Set([column[0]!, byY[0]!, byY[byY.length - 1]!, column[column.length - 1]!]);
      run.push(...column.filter((p) => keep.has(p)));
    }
    column = [];
  };
  const flushRun = () => {
    flushColumn();
    if (run.length === 1) parts.push(`M${round(run[0]![0])} ${round(run[0]![1])}h0`);
    else if (run.length > 1) parts.push(run.map(([x, y], i) => `${i ? 'L' : 'M'}${round(x)} ${round(y)}`).join(''));
    run = [];
    columnX = NaN;
  };

  for (let i = 0; i < t.length; i++) {
    const time = t[i]!;
    const value = v[i]!;
    if (time < since) {
      prevT = time;
      continue;
    }
    if (!Number.isFinite(value) || time - prevT > maxGapMs) flushRun();
    prevT = time;
    if (!Number.isFinite(value)) {
      last = null;
      continue;
    }
    const x = xOf(time);
    const point: [number, number] = [x, yOf(value)];
    if (Math.floor(x) !== columnX) {
      flushColumn();
      columnX = Math.floor(x);
    }
    column.push(point);
    last = { x: point[0], y: point[1] };
  }
  flushRun();
  if (last && now - (t[t.length - 1] ?? -Infinity) > maxGapMs) last = null;
  return { d: parts.join(''), last };
}
