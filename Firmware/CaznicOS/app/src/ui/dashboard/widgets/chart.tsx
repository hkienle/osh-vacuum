/**
 * `chart` (Dashboard chart block): up to four wired values as lines over the last 10 s, 30 s or a minute, from the
 * live history. The SVG is drawn at the card's measured width in pixels, so lines and labels stay crisp at any size;
 * it redraws once per animation frame while values arrive (twice a second with reduced motion) and rests when they
 * stop.
 */
import { useCallback, useEffect, useId, useMemo, useRef, useState } from 'react';
import s from './blocks.module.css';
import { live } from '../../../state/live';
import { useStore } from '../../../state/store';
import { formatNumber } from '../../format';
import type { ConfigDoc } from '../../../protocol/messages';
import type { CatalogIndex } from '../../../model/catalog';
import { extent, fixedScale, linePath, niceScale, tickText, timeTicks, type Plot } from './chart-math';
import { DEFAULT_DECIMALS, resolveUnit, sourceFormat, sourceLabel, sourceOf, useNodeParams } from './wired';
import type { CompositeProps } from './registry';

/** The block's line inputs, in legend and colour order. */
export const LINE_INPUTS = ['a', 'b', 'c', 'd'] as const;
const WINDOWS = [10, 30, 60];
const DEFAULT_WINDOW = 30;
/** Height of the drawing; the legend follows below. */
const HEIGHT = 184;
/** Room above the plot for the unit, over the value labels. */
const PAD_TOP = 24;
const PAD_BOTTOM = 22;
/** Width of one character of the 10 px mono axis labels. */
const CHAR_W = 6.1;
/** No new value for this long: the chart stops redrawing until the next one. */
const IDLE_MS = 1000;
const REDUCED_FRAME_MS = 500;

export interface ChartLine {
  /** The input, "a" … "d"; also picks the colour. */
  input: (typeof LINE_INPUTS)[number];
  /** Live key of the input, "node.a". */
  key: string;
  /** Series number 1…4 (Line 1 is always the first colour, whatever else is wired). */
  series: number;
  /** The wired source: "Battery · Current". */
  label: string;
  unit: string;
  decimals: number;
}

/** The wired lines of a chart block and the unit of its axis (its own, else the lines' unit when they share one). */
export function chartLines(doc: ConfigDoc, catalog: CatalogIndex, nodeId: string): { lines: ChartLine[]; unit: string } {
  const node = doc.nodes.find((n) => n.id === nodeId);
  const own = node ? catalog.effectiveParams(node).unit : undefined;
  const lines: ChartLine[] = [];
  const units: string[] = [];
  LINE_INPUTS.forEach((input, i) => {
    const source = sourceOf(doc, `${nodeId}.${input}`);
    if (!source) return;
    const format = sourceFormat(doc, catalog, source);
    units.push(format.unit ?? '');
    lines.push({
      input,
      key: `${nodeId}.${input}`,
      series: i + 1,
      label: sourceLabel(doc, catalog, source),
      unit: '',
      decimals: format.decimals ?? DEFAULT_DECIMALS,
    });
  });
  // Lines in different units share no axis unit: the legend names each one's.
  const mixed = new Set(units.filter(Boolean)).size > 1;
  const unit = resolveUnit(own, mixed ? '' : units.find(Boolean));
  // Each line reads in its source's unit; one without a unit borrows the axis's.
  return { lines: lines.map((line, i) => ({ ...line, unit: units[i] || unit })), unit };
}

export function ChartWidget({ card }: CompositeProps) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const params = useNodeParams(card.node);
  const { lines, unit } = useMemo(() => chartLines(doc, catalog, card.node), [doc, catalog, card.node]);
  const windowS = WINDOWS.includes(Number(params.window)) ? Number(params.window) : DEFAULT_WINDOW;
  const fixed = params.scale === 'fixed' ? { min: Number(params.min ?? 0), max: Number(params.max ?? 100) } : null;
  const [width, measure] = useWidth();
  const now = useFrameClock(lines.map((l) => l.key));
  const clipId = `chart-${useSafeId()}`;

  if (lines.length === 0) {
    return (
      <div className={s.chartEmpty} style={{ height: HEIGHT }}>
        <svg className={s.chartEmptyGrid} aria-hidden>
          <line x1="0" x2="100%" y1="25%" y2="25%" />
          <line x1="0" x2="100%" y1="50%" y2="50%" />
          <line x1="0" x2="100%" y1="75%" y2="75%" />
        </svg>
        <span>Wire a value into Line 1</span>
      </div>
    );
  }

  const windowMs = windowS * 1000;
  const histories = lines.map((line) => live.history(line.key, windowS + 1, now));
  const [lo, hi] = extent(histories, now, windowMs);
  const scale = fixed ? fixedScale(fixed.min, fixed.max) : niceScale(lo, hi);
  const labels = scale.ticks.map((tick) => tickText(tick, scale.decimals));
  const gutter = Math.ceil(Math.max(3, unit.length, ...labels.map((l) => l.length)) * CHAR_W) + 10;
  const plot: Plot = { x: gutter, y: PAD_TOP, w: Math.max(1, width - gutter - 4), h: HEIGHT - PAD_TOP - PAD_BOTTOM };
  const yOf = (value: number) => plot.y + plot.h * (1 - (value - scale.lo) / (scale.hi - scale.lo || 1));
  const crisp = (y: number) => Math.round(y) + 0.5;
  const spoken = lines.map((line) => `${line.label} ${valueText(line)}`).join(', ');

  return (
    <div className={s.chart}>
      <div ref={measure} className={s.chartFrame} style={{ height: HEIGHT }}>
        {width > 0 && (
          <svg className={s.chartSvg} width={width} height={HEIGHT} viewBox={`0 0 ${width} ${HEIGHT}`} role="img" aria-label={`Chart of the last ${windowS} seconds: ${spoken}`}>
            <defs>
              <clipPath id={clipId}>
                <rect x={plot.x} y={plot.y - 2} width={plot.w + 4} height={plot.h + 4} />
              </clipPath>
            </defs>
            <g className={s.chartGrid}>
              {scale.ticks.map((tick, i) => (
                <g key={tick}>
                  <line x1={plot.x} x2={plot.x + plot.w} y1={crisp(yOf(tick))} y2={crisp(yOf(tick))} data-zero={tick === 0 && scale.lo < 0} />
                  <text x={plot.x - 8} y={yOf(tick)} dy="0.35em" textAnchor="end">
                    {labels[i]}
                  </text>
                </g>
              ))}
              <line className={s.chartBase} x1={plot.x} x2={plot.x + plot.w} y1={crisp(plot.y + plot.h)} y2={crisp(plot.y + plot.h)} />
              {timeTicks(windowS).map((tick, i, all) => (
                <text
                  key={tick.ago}
                  x={plot.x + plot.w * (1 - tick.ago / windowS)}
                  y={HEIGHT - 6}
                  textAnchor={i === 0 ? 'start' : i === all.length - 1 ? 'end' : 'middle'}
                >
                  {tick.label}
                </text>
              ))}
              {unit && (
                <text className={s.chartUnit} x={plot.x - 8} y={10} textAnchor="end">
                  {unit}
                </text>
              )}
            </g>
            <g clipPath={`url(#${clipId})`}>
              {lines.map((line, i) => {
                const path = linePath(histories[i]!.t, histories[i]!.v, { now, windowMs, plot, scale });
                return (
                  <g key={line.key} className={s.series} data-series={line.series}>
                    <path className={s.seriesLine} d={path.d} />
                    {path.last && <circle className={s.seriesDot} cx={path.last.x} cy={path.last.y} r={3} />}
                  </g>
                );
              })}
            </g>
          </svg>
        )}
      </div>
      <ul className={s.legend} data-count={lines.length}>
        {lines.map((line) => {
          const text = valueText(line);
          return (
            <li key={line.key} className={s.legendItem}>
              <span className={s.swatch} data-series={line.series} aria-hidden />
              <span className={s.legendName} title={line.label}>
                {line.label}
              </span>
              <span className={s.legendValue} data-invalid={text === null}>
                {text ?? '--'}
                {text !== null && line.unit && <span className={s.legendUnit}>{line.unit}</span>}
              </span>
            </li>
          );
        })}
      </ul>
    </div>
  );
}

/** The line's current value with its decimals, or null while invalid. */
function valueText(line: ChartLine): string | null {
  const value = live.get(line.key);
  return typeof value === 'number' && Number.isFinite(value) ? formatNumber(value, line.decimals) : null;
}

/** A React id that is safe inside url(#…). */
function useSafeId(): string {
  return useId().replace(/[^a-zA-Z0-9_-]/g, '');
}

/** The element's content width in whole pixels (0 until measured), following resizes. */
function useWidth(): [number, (el: HTMLDivElement | null) => void] {
  const [width, setWidth] = useState(0);
  const observer = useRef<ResizeObserver | null>(null);
  const measure = useCallback((el: HTMLDivElement | null) => {
    observer.current?.disconnect();
    observer.current = null;
    if (!el) return;
    setWidth(Math.floor(el.clientWidth));
    if (typeof ResizeObserver === 'undefined') return;
    observer.current = new ResizeObserver(([entry]) => {
      if (entry) setWidth(Math.floor(entry.contentRect.width));
    });
    observer.current.observe(el);
  }, []);
  return [width, measure];
}

/**
 * The time the chart is drawn at. While any of `keys` gets values it advances every animation frame, so the lines
 * glide instead of stepping at the telemetry rate; with reduced motion it advances twice a second. A second after the
 * last value it rests.
 */
function useFrameClock(keys: string[]): number {
  const [now, setNow] = useState(() => performance.now());
  const joined = keys.join('\n');
  useEffect(() => {
    const list = joined ? joined.split('\n') : [];
    const reduced = typeof matchMedia === 'function' && matchMedia('(prefers-reduced-motion: reduce)').matches;
    let frame = 0;
    let lastValue = performance.now();
    let lastDraw = 0;
    const tick = () => {
      frame = 0;
      const time = performance.now();
      if (!reduced || time - lastDraw >= REDUCED_FRAME_MS) {
        lastDraw = time;
        setNow(time);
      }
      if (time - lastValue < IDLE_MS) frame = requestAnimationFrame(tick);
    };
    const onValue = () => {
      lastValue = performance.now();
      if (!frame) frame = requestAnimationFrame(tick);
    };
    const unsubscribe = list.map((key) => live.subscribe(key, onValue));
    onValue();
    return () => {
      unsubscribe.forEach((off) => off());
      if (frame) cancelAnimationFrame(frame);
    };
  }, [joined]);
  return now;
}
