/**
 * The dashboard blocks (Dashboard value, chart, peak): their cards, the chart's scales and paths, and unit and decimals
 * from what is wired into them. The descriptors are written here, so the tests do not wait for the firmware's catalog.
 */
import { describe, expect, it } from 'vitest';
import type { ConfigDoc, NodeTypeDescriptor } from '../../protocol/messages';
import { CatalogIndex } from '../../model/catalog';
import { FIXTURE_DESCRIPTORS, defaultConfig } from '../../test/catalog-fixture';
import { deriveCards } from './derive';
import { extent, fixedScale, linePath, niceScale, niceStep, timeTicks } from './widgets/chart-math';
import { inputFormat, resolveDecimals, resolveUnit, sourceOf } from './widgets/wired';
import { chartLines } from './widgets/chart';

const num = (id: string, name: string, extra: Record<string, unknown> = {}) => ({ id, name, type: 'num' as const, live: true, ...extra });
const decimalsParam = {
  id: 'decimals',
  name: 'Decimals',
  type: 'enum' as const,
  expert: true,
  default: 'auto',
  options: [{ v: 'auto', label: 'Auto' }, { v: 0, label: '0' }, { v: 1, label: '1' }, { v: 2, label: '2' }, { v: 3, label: '3' }],
};
const unitParam = { id: 'unit', name: 'Unit', type: 'text' as const, default: '', max_len: 8 };

const DSP_VALUE = {
  type: 'dsp_value', rev: 1, name: 'Dashboard value', category: 'output', summary: '', source: 'native',
  inputs: [num('value', 'Value')], outputs: [], params: [unitParam, decimalsParam], resources: [],
  dashboard: { widget: 'big_value' },
} as NodeTypeDescriptor;

const DSP_CHART = {
  type: 'dsp_chart', rev: 1, name: 'Dashboard chart', category: 'output', summary: '', source: 'native',
  inputs: [num('a', 'Line 1'), num('b', 'Line 2'), num('c', 'Line 3'), num('d', 'Line 4')],
  outputs: [],
  params: [
    { id: 'window', name: 'Window', type: 'enum', default: 30, options: [{ v: 10, label: '10 s' }, { v: 30, label: '30 s' }, { v: 60, label: '1 min' }] },
    { id: 'scale', name: 'Scale', type: 'enum', default: 'auto', options: [{ v: 'auto', label: 'Auto' }, { v: 'fixed', label: 'Fixed' }] },
    { id: 'min', name: 'Min', type: 'num', default: 0, show_if: { param: 'scale', is: 'fixed' } },
    { id: 'max', name: 'Max', type: 'num', default: 100, show_if: { param: 'scale', is: 'fixed' } },
    unitParam,
  ],
  resources: [],
  dashboard: { widget: 'chart' },
} as NodeTypeDescriptor;

const DSP_PEAK = {
  type: 'dsp_peak', rev: 1, name: 'Dashboard peak', category: 'output', summary: '', source: 'native',
  inputs: [num('value', 'Value'), { id: 'reset', name: 'Reset', type: 'bool' }, { id: 'press', name: 'Reset button', type: 'bool', expert: true }],
  outputs: [{ id: 'peak', name: 'Peak', type: 'num' }],
  params: [
    { id: 'mode', name: 'Mode', type: 'enum', default: 'max', options: [{ v: 'max', label: 'Highest' }, { v: 'min', label: 'Lowest' }] },
    unitParam,
    decimalsParam,
  ],
  resources: [],
  dashboard: { widget: 'peak' },
} as NodeTypeDescriptor;

const BATTERY = {
  type: 'bat_meter', rev: 1, name: 'Battery meter', category: 'input', summary: '', source: 'native',
  inputs: [],
  outputs: [
    { id: 'current', name: 'Current', type: 'num', unit: 'A', decimals: 2 },
    { id: 'voltage', name: 'Voltage', type: 'num', unit: 'V', decimals: 1 },
    { id: 'count', name: 'Count', type: 'num' },
  ],
  params: [],
  resources: [],
} as NodeTypeDescriptor;

const catalog = new CatalogIndex([...FIXTURE_DESCRIPTORS, DSP_VALUE, DSP_CHART, DSP_PEAK, BATTERY]);

function withBlocks(): ConfigDoc {
  const doc = defaultConfig();
  doc.nodes.push(
    { id: 'bat', type: 'bat_meter', ui: { x: 0, y: 900, label: 'Akku' } },
    { id: 'big', type: 'dsp_value', ui: { x: 900, y: 100 } },
    { id: 'chart1', type: 'dsp_chart', ui: { x: 900, y: 200 } },
    { id: 'top', type: 'dsp_peak', ui: { x: 900, y: 300 } },
  );
  doc.links.push(['bat.current', 'big.value'], ['bat.current', 'top.value'], ['bat.voltage', 'chart1.b'], ['bat.current', 'chart1.d']);
  return doc;
}

describe('dashboard block cards', () => {
  it('gives each block its composite widget, the chart two columns', () => {
    const cards = deriveCards(withBlocks(), catalog, false);
    expect(cards.map((c) => [c.node, c.composite?.widget, c.size])).toEqual([
      ['big', 'big_value', 1],
      ['chart1', 'chart', 2],
      ['top', 'peak', 1],
    ]);
    for (const card of cards) {
      expect(card.ports).toEqual([]);
      expect(card.composite?.ports).toEqual({});
    }
  });

  it('shows a block even when nothing is wired into it', () => {
    const doc = withBlocks();
    doc.links = [];
    expect(deriveCards(doc, catalog, true).map((c) => c.node)).toEqual(['big', 'chart1', 'top']);
  });

  it('maps composite roles to input ports too', () => {
    const mapped = new CatalogIndex([...FIXTURE_DESCRIPTORS, { ...DSP_VALUE, dashboard: { widget: 'big_value', ports: { main: 'value' } } }]);
    const doc = defaultConfig();
    doc.nodes.push({ id: 'big', type: 'dsp_value' });
    const [card] = deriveCards(doc, mapped, true);
    expect(card!.composite).toMatchObject({ ports: { main: 'big.value' }, descs: { main: { id: 'value' } } });
  });
});

describe('unit and decimals from the wired source', () => {
  it('finds the source of an input', () => {
    expect(sourceOf(withBlocks(), 'big.value')).toBe('bat.current');
    expect(sourceOf(withBlocks(), 'chart1.a')).toBeNull();
  });

  it('prefers the block, then the source, then nothing and one decimal', () => {
    expect(resolveUnit('', 'A')).toBe('A');
    expect(resolveUnit('  ', 'A')).toBe('A');
    expect(resolveUnit('mA', 'A')).toBe('mA');
    expect(resolveUnit(undefined, undefined)).toBe('');
    expect(resolveDecimals('auto', 2)).toBe(2);
    expect(resolveDecimals(0, 2)).toBe(0);
    expect(resolveDecimals('3', 2)).toBe(3);
    expect(resolveDecimals('auto', undefined)).toBe(1);
  });

  it('reads the wired port of the working graph', () => {
    const doc = withBlocks();
    expect(inputFormat(doc, catalog, 'big', 'value')).toEqual({ unit: 'A', decimals: 2, source: 'bat.current', label: 'Akku · Current' });
    doc.nodes.find((n) => n.id === 'big')!.params = { unit: 'amp', decimals: 0 };
    expect(inputFormat(doc, catalog, 'big', 'value')).toMatchObject({ unit: 'amp', decimals: 0 });
    doc.links = [];
    expect(inputFormat(doc, catalog, 'big', 'value')).toEqual({ unit: 'amp', decimals: 0, source: null, label: null });
  });

  it('follows a peak wired on into a value', () => {
    const doc = withBlocks();
    doc.links = doc.links.filter(([, to]) => to !== 'big.value');
    doc.links.push(['top.peak', 'big.value']);
    expect(inputFormat(doc, catalog, 'big', 'value')).toMatchObject({ unit: 'A', decimals: 2, label: 'Dashboard peak · Peak' });
  });

  it('lists only the wired chart lines, each in its source unit, and no axis unit when they differ', () => {
    const { lines, unit } = chartLines(withBlocks(), catalog, 'chart1');
    expect(lines.map((l) => [l.input, l.series, l.label, l.unit, l.decimals])).toEqual([
      ['b', 2, 'Akku · Voltage', 'V', 1],
      ['d', 4, 'Akku · Current', 'A', 2],
    ]);
    expect(unit).toBe('');
    const same = withBlocks();
    same.links = same.links.filter(([, to]) => to !== 'chart1.d');
    expect(chartLines(same, catalog, 'chart1').unit).toBe('V');
    const doc = withBlocks();
    doc.links.push(['bat.count', 'chart1.a']);
    doc.nodes.find((n) => n.id === 'chart1')!.params = { unit: 'x' };
    const own = chartLines(doc, catalog, 'chart1');
    expect(own.unit).toBe('x');
    expect(own.lines[0]).toMatchObject({ input: 'a', unit: 'x', decimals: 1 });
  });
});

describe('chart scales', () => {
  it('picks round steps', () => {
    expect([0.7, 1.5, 2.2, 3, 7, 0.03].map(niceStep)).toEqual([1, 2, 2.5, 5, 10, 0.05]);
  });

  it('rounds the bounds out and starts at zero when the values reach halfway to it', () => {
    expect(niceScale(2.3, 11.8)).toEqual({ lo: 0, hi: 15, ticks: [0, 5, 10, 15], decimals: 0 });
    const battery = niceScale(22.1, 25.3);
    expect(battery.lo).toBe(22);
    expect(battery.hi).toBe(26);
    expect(niceScale(-9, -4).hi).toBe(0);
    expect(niceScale(-3, 7)).toMatchObject({ lo: -5, hi: 7.5, ticks: [-5, -2.5, 0, 2.5, 5, 7.5] });
  });

  it('gives a flat line or no values room and clean ticks', () => {
    expect(niceScale(Infinity, -Infinity)).toMatchObject({ lo: 0, hi: 1 });
    expect(niceScale(0, 0)).toMatchObject({ lo: -1, hi: 1 });
    const flat = niceScale(12, 12);
    expect(flat.lo).toBeLessThan(12);
    expect(flat.hi).toBeGreaterThan(12);
    expect(niceScale(0, 0.9).ticks).toEqual([0, 0.25, 0.5, 0.75, 1]);
    expect(niceScale(0, 0.9).decimals).toBe(2);
  });

  it('keeps a fixed range exactly, grid lines inside it', () => {
    expect(fixedScale(0, 100)).toEqual({ lo: 0, hi: 100, ticks: [0, 25, 50, 75, 100], decimals: 0 });
    expect(fixedScale(30, -10)).toMatchObject({ lo: -10, hi: 30, ticks: [-10, 0, 10, 20, 30] });
    expect(fixedScale(5, 5)).toMatchObject({ lo: 5, hi: 6 });
  });

  it('finds the extent of the window only', () => {
    const series = [{ t: [0, 500, 1000], v: [100, 2, NaN] }, { t: [900], v: [-1] }];
    expect(extent(series, 1000, 600)).toEqual([-1, 2]);
    expect(extent([], 1000, 600)).toEqual([Infinity, -Infinity]);
  });

  it('labels the time axis', () => {
    expect(timeTicks(30).map((t) => t.label)).toEqual(['−30 s', '−20 s', '−10 s', 'now']);
    expect(timeTicks(10).map((t) => t.ago)).toEqual([10, 5, 0]);
    expect(timeTicks(60).map((t) => t.ago)).toEqual([60, 45, 30, 15, 0]);
  });
});

describe('chart paths', () => {
  const plot = { x: 0, y: 0, w: 100, h: 100 };
  const base = { now: 10_000, windowMs: 10_000, plot, scale: { lo: 0, hi: 10 } };

  it('maps time to x and value to y', () => {
    const path = linePath([0, 5_000, 10_000], [0, 5, 10], { ...base, maxGapMs: 6_000 });
    expect(path.d).toBe('M0 100L50 50L100 0');
    expect(path.last).toEqual({ x: 100, y: 0 });
  });

  it('breaks the line at invalid samples and long pauses', () => {
    const invalid = linePath([1_000, 2_000, 3_000, 4_000, 5_000], [1, 2, NaN, 4, 5], base);
    expect(invalid.d.match(/M/g)).toHaveLength(2);
    const paused = linePath([1_000, 2_000, 7_000, 8_000], [1, 2, 3, 4], base);
    expect(paused.d.match(/M/g)).toHaveLength(2);
  });

  it('draws a lone sample as a dot and leaves out samples before the window', () => {
    expect(linePath([-5_000, 5_000], [3, 5], base).d).toBe('M50 50h0');
    expect(linePath([], [], base)).toEqual({ d: '', last: null });
  });

  it('drops the end marker when the line does not reach now', () => {
    expect(linePath([1_000, 2_000], [1, 2], base).last).toBeNull();
    expect(linePath([9_000, 9_500, 10_000], [1, 2, NaN], base).last).toBeNull();
  });

  it('thins samples in one pixel column to the first, lowest, highest and last', () => {
    const t = Array.from({ length: 20 }, (_, i) => 9_000 + i);
    const v = t.map((_, i) => (i === 7 ? 10 : i === 12 ? 0 : 5));
    const path = linePath(t, v, base);
    const points = path.d.split(/[ML]/).filter(Boolean);
    expect(points).toHaveLength(4);
    expect(path.d).toContain(' 0L');
    expect(path.d).toContain(' 100L');
  });
});
