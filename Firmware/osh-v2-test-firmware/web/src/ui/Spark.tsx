import { useEffect, useState } from 'react';
import { getSeries } from '../history';

/** Tiny sparkline from the history ring buffer (last `windowS` seconds), redrawn twice a second. */
export function Spark({ src = 'tel', field, windowS = 30, w = 72, h = 18 }: { src?: string; field: string; windowS?: number; w?: number; h?: number }) {
  const [, tick] = useState(0);
  useEffect(() => {
    const t = setInterval(() => tick((x) => x + 1), 500);
    return () => clearInterval(t);
  }, []);
  const [ts, vs] = getSeries(src, [field], windowS) as [number[], (number | null)[]];
  const now = Date.now() / 1000;
  const pts: [number, number][] = [];
  let lo = Infinity;
  let hi = -Infinity;
  for (let i = 0; i < ts.length; i++) {
    const v = vs[i];
    if (v === null) continue;
    lo = Math.min(lo, v);
    hi = Math.max(hi, v);
  }
  if (hi - lo < 1e-9) {
    lo -= 1;
    hi += 1;
  }
  for (let i = 0; i < ts.length; i++) {
    const v = vs[i];
    if (v === null) continue;
    const x = w - ((now - ts[i]) / windowS) * w;
    const y = h - 2 - ((v - lo) / (hi - lo)) * (h - 4);
    pts.push([Math.max(0, x), y]);
  }
  const d = pts.map(([x, y], i) => `${i ? 'L' : 'M'}${x.toFixed(1)} ${y.toFixed(1)}`).join('');
  const area = pts.length > 1 ? `${d}L${pts[pts.length - 1][0].toFixed(1)} ${h}L${pts[0][0].toFixed(1)} ${h}Z` : '';
  return (
    <svg className="spark" width={w} height={h} viewBox={`0 0 ${w} ${h}`}>
      {area && <path d={area} className="spark-a" />}
      {d && <path d={d} className="spark-l" />}
    </svg>
  );
}
