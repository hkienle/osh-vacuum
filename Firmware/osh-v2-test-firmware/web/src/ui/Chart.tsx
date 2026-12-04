import { useEffect, useRef } from 'react';
import uPlot from 'uplot';
import 'uplot/dist/uPlot.min.css';
import { getSeries } from '../history';
import { cssVar, useTheme } from '../theme';
import { num } from '../lib/fmt';

export interface ChartSeries { field: string; label: string }

interface Props {
  src: string;               // history source: "tel" or "dev:<id>"
  series: ChartSeries[];
  unit: string;
  title?: string;
  digits?: number;
  height?: number;
  windowS?: number;
  min?: number;
  max?: number;
}

const COLORS = ['--accent', '--violet', '--text-2', '--warn'];

function hexA(c: string, a: number) {
  if (c.startsWith('#') && c.length === 7) return c + Math.round(a * 255).toString(16).padStart(2, '0');
  return c;
}

export function Chart({ src, series, unit, title, digits = 1, height = 120, windowS = 60, min, max }: Props) {
  const box = useRef<HTMLDivElement>(null);
  const last = useRef<HTMLSpanElement>(null);
  const theme = useTheme();
  const key = series.map((s) => s.field).join(',');

  useEffect(() => {
    const el = box.current;
    if (!el) return;
    const grid = cssVar('--line');
    const axis = cssVar('--text-3');
    const font = `10px ${cssVar('--mono')}`;
    const colors = COLORS.map(cssVar);
    const opts: uPlot.Options = {
      width: el.clientWidth || 300,
      height,
      legend: { show: false },
      padding: [6, 4, 0, 0],
      cursor: { drag: { x: false, y: false }, points: { size: 5 }, y: false },
      scales: {
        x: { time: true },
        y: min !== undefined && max !== undefined ? { range: [min, max] } : { range: (_u, lo, hi) => pad(lo, hi) },
      },
      axes: [
        {
          stroke: axis, grid: { show: false }, ticks: { show: false }, font, size: 18, space: 80, gap: 2,
          values: (_u, vals) => vals.map((v) => new Date(v * 1000).toLocaleTimeString('de-DE', { hour: '2-digit', minute: '2-digit', second: '2-digit' })),
        },
        {
          stroke: axis, grid: { stroke: grid, width: 1 }, ticks: { show: false }, font, size: 44, gap: 4, space: 26,
          values: (_u, vals) => vals.map((v) => num(v, digits > 2 ? 2 : digits)),
        },
      ],
      series: [
        {},
        ...series.map((s, i) => {
          const c = colors[i % colors.length];
          return {
            label: s.label, width: 1.5, stroke: c, points: { show: false }, spanGaps: false,
            fill: i === 0 && series.length === 1
              ? (u: uPlot) => {
                  const g = u.ctx.createLinearGradient(0, u.bbox.top, 0, u.bbox.top + u.bbox.height);
                  g.addColorStop(0, hexA(c, 0.22));
                  g.addColorStop(1, hexA(c, 0));
                  return g;
                }
              : undefined,
          };
        }),
      ],
    };
    const fields = series.map((s) => s.field);
    const u = new uPlot(opts, getSeries(src, fields, windowS) as uPlot.AlignedData, el);
    const tick = () => {
      const now = Date.now() / 1000;
      const data = getSeries(src, fields, windowS);
      u.batch(() => {
        u.setData(data as uPlot.AlignedData, false);
        u.setScale('x', { min: now - windowS, max: now });
      });
      if (last.current && series.length === 1) {
        const arr = data[1] as (number | null)[];
        last.current.textContent = num(arr[arr.length - 1], digits);
      }
    };
    tick();
    const timer = setInterval(tick, 250);
    const ro = new ResizeObserver(() => u.setSize({ width: el.clientWidth, height }));
    ro.observe(el);
    return () => {
      clearInterval(timer);
      ro.disconnect();
      u.destroy();
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [src, key, theme, height, windowS, min, max, digits]);

  return (
    <div className="chart">
      <div className="chart-h" data-tip={`Verlauf · letzte ${windowS} s\n${src === 'tel' ? 'Aus der Telemetrie (10 Hz USB, 5 Hz BLE)' : 'Live-Werte des Geräts (5 Hz)'}\nGepuffert seit dem Laden der Seite (max. 120 s)`}>
        <span className="chart-t">{title ?? series.map((s) => s.label).join(' · ')}</span>
        {series.length > 1 && series.map((s, i) => (
          <span key={s.field} className="chart-key"><i style={{ background: `var(${COLORS[i % COLORS.length]})` }} />{s.label}</span>
        ))}
        <span className="grow" />
        {series.length === 1 && <span className="chart-last num"><span className="num-v" ref={last}>–</span><span className="num-u">{unit}</span></span>}
        {series.length > 1 && <span className="chart-unit">{unit}</span>}
      </div>
      <div ref={box} className="chart-box" />
    </div>
  );
}

function pad(lo: number | null, hi: number | null): [number, number] {
  if (lo === null || hi === null) return [0, 1];
  if (lo === hi) return [lo - 1, hi + 1];
  const p = (hi - lo) * 0.12;
  return [lo - p, hi + p];
}
