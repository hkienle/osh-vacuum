// Ring buffers for live charts, outside the React store (charts pull from here on their own timer).

const MAX = 1200; // 120 s at 10 Hz

interface Source { t: number[]; f: Map<string, (number | null)[]> }

const sources = new Map<string, Source>();

export function pushSample(src: string, values: Record<string, number | null | undefined>, t = Date.now() / 1000) {
  let s = sources.get(src);
  if (!s) {
    s = { t: [], f: new Map() };
    sources.set(src, s);
  }
  const len = s.t.length;
  s.t.push(t);
  for (const [k, v] of Object.entries(values)) {
    let arr = s.f.get(k);
    if (!arr) {
      arr = new Array(len).fill(null);
      s.f.set(k, arr);
    }
    arr.push(typeof v === 'number' && Number.isFinite(v) ? v : null);
  }
  for (const arr of s.f.values()) if (arr.length < s.t.length) arr.push(null);
  if (s.t.length > MAX) {
    const cut = s.t.length - MAX;
    s.t.splice(0, cut);
    for (const arr of s.f.values()) arr.splice(0, cut);
  }
}

export function getSeries(src: string, fields: string[], windowS: number): [number[], ...(number | null)[][]] {
  const s = sources.get(src);
  if (!s || s.t.length === 0) return [[], ...fields.map(() => [])];
  const tMin = Date.now() / 1000 - windowS;
  let i0 = 0;
  while (i0 < s.t.length && s.t[i0] < tMin) i0++;
  return [s.t.slice(i0), ...fields.map((f) => (s.f.get(f) ?? []).slice(i0))];
}

export function clearHistory() {
  sources.clear();
}
