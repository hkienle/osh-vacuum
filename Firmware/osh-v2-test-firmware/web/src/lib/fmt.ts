const cache = new Map<number, Intl.NumberFormat>();
const nf = (d: number) => {
  let f = cache.get(d);
  if (!f) {
    f = new Intl.NumberFormat('de-DE', { minimumFractionDigits: d, maximumFractionDigits: d, useGrouping: false });
    cache.set(d, f);
  }
  return f;
};

/** Number with fixed decimals in German notation; "–" for null/undefined/NaN. */
export function num(v: unknown, digits = 1): string {
  return typeof v === 'number' && Number.isFinite(v) ? nf(digits).format(v) : '–';
}

export function hhmmss(ts: number): string {
  const d = new Date(ts);
  return [d.getHours(), d.getMinutes(), d.getSeconds()].map((x) => String(x).padStart(2, '0')).join(':');
}

export function duration(ms: number): string {
  const s = Math.floor(ms / 1000);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  return h ? `${h} h ${m} min` : m ? `${m} min ${s % 60} s` : `${s} s`;
}

export const rgbHex = (h: string) => h.replace('#', '').toLowerCase();
