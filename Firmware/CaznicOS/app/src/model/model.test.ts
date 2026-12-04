import { describe, expect, it } from 'vitest';
import * as graph from './graph';
import { hasErrors, validateConfig } from './validate';
import { deriveSettings } from './settings';
import { tidyLayout } from './layout';
import { migrateConfig } from './migrate';
import { firstFitting, visiblePorts } from './ports';
import { FIXTURE_DESCRIPTORS, defaultConfig, fixtureCatalog } from '../test/catalog-fixture';
import { CatalogIndex, driverBus, moduleCurrentMa } from './catalog';
import type { ConfigDoc, NodeTypeDescriptor } from '../protocol/messages';

const catalog = fixtureCatalog();
const rules = (doc: ConfigDoc) => validateConfig(doc, catalog).map((p) => p.rule);

describe('graph edits', () => {
  it('adds a node with a unique id and pins its setting params', () => {
    const { doc, id } = graph.addNode(defaultConfig(), catalog, { type: 'levels', x: 0, y: 0 });
    expect(id).toBe('levels');
    expect(doc.settings).toContainEqual({ node: 'levels', param: 'levels' });
    const again = graph.addNode(doc, catalog, { type: 'levels', x: 0, y: 0 });
    expect(again.id).toBe('levels_2');
  });

  it('stores only values that differ from the default', () => {
    const doc = graph.setParams(defaultConfig(), catalog, 'motor', { max_speed: 80, freq_hz: 1000 });
    expect(graph.findNode(doc, 'motor')!.params).toEqual({ max_speed: 80 });
    const back = graph.setParams(doc, catalog, 'motor', { max_speed: 100 });
    expect(graph.findNode(back, 'motor')!.params).toBeUndefined();
  });

  it('replaces the link into an input (one link per input)', () => {
    const doc = graph.connect(defaultConfig(), { node: 'trig', port: 'down' }, { node: 'motor', port: 'speed' });
    expect(doc.links.filter(([, to]) => to === 'motor.speed')).toEqual([['trig.down', 'motor.speed']]);
  });

  it('renames a node and carries links and settings', () => {
    const doc = graph.renameNode(defaultConfig(), 'speed', { id: 'stage' });
    expect(doc.links).toContainEqual(['stage.value', 'motor.speed']);
    expect(doc.settings![0]!.node).toBe('stage');
  });

  it('keeps the board\'s own name "system" free', () => {
    expect(() => graph.renameNode(defaultConfig(), 'speed', { id: 'system' })).toThrow(/reserved/);
    expect(graph.uniqueNodeId(defaultConfig(), 'System')).toBe('system_2');
  });

  it('removes nodes with their links and pins', () => {
    const doc = graph.removeNodes(defaultConfig(), ['speed']);
    expect(doc.links.some(([from, to]) => from.startsWith('speed.') || to.startsWith('speed.'))).toBe(false);
    expect(doc.settings!.some((s) => s.node === 'speed')).toBe(false);
  });
});

describe('validation', () => {
  it('accepts the default configuration', () => {
    expect(hasErrors(validateConfig(defaultConfig(), catalog))).toBe(false);
  });

  it('reports unknown types, ports and bad params', () => {
    let doc = defaultConfig();
    doc = { ...doc, nodes: [...doc.nodes, { id: 'ghost', type: 'nope' }] };
    doc = { ...doc, links: [...doc.links, ['speed.nope', 'leds.level']] };
    doc = graph.setParams(doc, catalog, 'motor', { max_speed: 150 });
    expect(rules(doc)).toEqual(expect.arrayContaining(['unknown_type', 'port', 'param']));
  });

  it('reports type mismatches and cycles', () => {
    let doc = graph.addNode(defaultConfig(), catalog, { type: 'map_range', id: 'a', x: 0, y: 0 }).doc;
    doc = graph.addNode(doc, catalog, { type: 'map_range', id: 'b', x: 0, y: 0 }).doc;
    doc = graph.connect(doc, { node: 'a', port: 'out' }, { node: 'b', port: 'in' });
    doc = graph.connect(doc, { node: 'b', port: 'out' }, { node: 'a', port: 'in' });
    expect(rules(doc)).toContain('cycle');
  });

  it('allows feedback through a previous node', () => {
    let doc = graph.addNode(defaultConfig(), catalog, { type: 'map_range', id: 'a', x: 0, y: 0 }).doc;
    doc = graph.addNode(doc, catalog, { type: 'previous', id: 'p', x: 0, y: 0 }).doc;
    doc = graph.connect(doc, { node: 'a', port: 'out' }, { node: 'p', port: 'in' });
    doc = graph.connect(doc, { node: 'p', port: 'out' }, { node: 'a', port: 'in' });
    expect(rules(doc)).not.toContain('cycle');
  });

  it('reports two modules claiming one button or overlapping LEDs', () => {
    let doc = graph.addNode(defaultConfig(), catalog, { type: 'button', id: 'trig2', params: { button: 'trig' }, x: 0, y: 0 }).doc;
    doc = graph.addNode(doc, catalog, { type: 'led_strip', id: 'leds2', params: { first: 5, count: 4 }, x: 0, y: 0 }).doc;
    expect(rules(doc).filter((r) => r === 'resource')).toHaveLength(2);
  });
});

describe('J40 modules', () => {
  const j40 = (type: string, driver: Partial<NonNullable<NodeTypeDescriptor['driver']>>, extra: Partial<NodeTypeDescriptor>) =>
    ({
      type,
      rev: 1,
      name: type,
      category: 'device',
      summary: '',
      source: 'driver',
      inputs: [],
      outputs: [],
      params: [],
      resources: [],
      driver: { id: type.slice(4), version: '1.0.0', kind: 'sensor', ...driver },
      ...extra,
    }) as NodeTypeDescriptor;
  const THERMO = j40('drv:tc', { spi: { hz: 1000000, cs: 'io10', current_ma: 2 } }, {
    params: [{ id: 'cs', name: 'Chip select', type: 'enum', default: 'io10', options: [{ v: 'io10', label: 'IO10' }, { v: 'io2', label: 'IO2' }] }],
    resources: ['spi:cs:{cs}'],
  });
  const TFT = j40('drv:tft', { spi: { hz: 12000000, dc: 'io2', current_ma: 50 } }, { resources: ['spi:cs:io10', 'pin:io2'] });
  const CO2 = j40('drv:co2', { uart: { baud: 9600, current_ma: 60 } }, { resources: ['uart:j40'] });
  const cat = new CatalogIndex([...FIXTURE_DESCRIPTORS, THERMO, TFT, CO2]);
  const problems = (nodes: ConfigDoc['nodes']) => validateConfig({ ...defaultConfig(), nodes: [...defaultConfig().nodes, ...nodes] }, cat);

  it('knows the bus and the current of a module', () => {
    expect([THERMO, TFT, CO2].map((d) => driverBus(d.driver))).toEqual(['spi', 'spi', 'uart']);
    expect(moduleCurrentMa(CO2.driver)).toBe(60);
  });

  it('lets two SPI modules share the bus on their own chip selects', () => {
    const found = problems([
      { id: 'a', type: 'drv:tc' },
      { id: 'b', type: 'drv:tc', params: { cs: 'io2' } },
      { id: 'air', type: 'drv:co2' },
    ]);
    expect(found.filter((p) => p.rule === 'resource')).toEqual([]);
  });

  it('reports IO2 taken twice, as a chip select and as a display\'s D/C line, and the UART taken twice', () => {
    const found = problems([
      { id: 'tft', type: 'drv:tft' },
      { id: 'b', type: 'drv:tc', params: { cs: 'io2' } },
      { id: 'air', type: 'drv:co2' },
      { id: 'air2', type: 'drv:co2' },
    ]).filter((p) => p.rule === 'resource');
    // Modules are named by their title (the fixture's descriptors are named by their type).
    expect(found.map((p) => p.msg)).toEqual([
      'J40 pin IO2 (as chip select) is already used by "drv:tft"',
      'The J40 UART is already used by "drv:co2"',
    ]);
  });
});

describe('settings, layout, migration', () => {
  it('derives the Settings tab from pins', () => {
    const groups = deriveSettings(defaultConfig(), catalog);
    expect(groups.map((g) => g.title)).toEqual(['Speed', 'Motor']);
    expect(groups[1]!.fields[0]).toMatchObject({ label: 'Maximum speed', value: 100 });
  });

  it('lays out nodes left to right by depth', () => {
    const positions = tidyLayout(defaultConfig(), catalog);
    expect(positions.trig!.x).toBeLessThan(positions.speed!.x);
    expect(positions.speed!.x).toBeLessThan(positions.motor!.x);
  });

  it('rejects newer formats', () => {
    expect(() => migrateConfig({ ...defaultConfig(), caznic: 2 })).toThrow();
  });
});

describe('fragments and insertion', () => {
  const catalog = fixtureCatalog();

  it('duplicates nodes with their inner links and fresh ids', () => {
    const doc = defaultConfig();
    const fragment = graph.extractFragment(doc, ['plus', 'speed']);
    expect(fragment.links).toEqual([['plus.click', 'speed.up']]);
    const { doc: next, ids } = graph.insertFragment(doc, catalog, fragment, { x: 32, y: 32 });
    expect(ids).toEqual(['plus_2', 'speed_2']);
    expect(next.links).toContainEqual(['plus_2.click', 'speed_2.up']);
    expect(graph.findNode(next, 'speed_2')?.ui).toMatchObject({ x: 352, y: 332, label: 'Speed' });
  });

  it('numbers a copy of a copy from the original id', () => {
    const doc = defaultConfig();
    const once = graph.insertFragment(doc, catalog, graph.extractFragment(doc, ['speed']), { x: 0, y: 0 });
    const twice = graph.insertFragment(once.doc, catalog, graph.extractFragment(once.doc, ['speed_2']), { x: 0, y: 0 });
    expect(twice.ids).toEqual(['speed_3']);
  });

  it('inserts a node into a link', () => {
    const doc = defaultConfig();
    const { doc: next, id } = graph.insertBetween(doc, catalog, {
      type: 'map_range',
      from: { node: 'speed', port: 'value' },
      to: { node: 'motor', port: 'speed' },
      params: { in_max: 50 },
      x: 400,
      y: 200,
    });
    expect(id).toBe('map_range');
    expect(next.links).toContainEqual(['speed.value', 'map_range.in']);
    expect(next.links).toContainEqual(['map_range.out', 'motor.speed']);
    expect(next.links).not.toContainEqual(['speed.value', 'motor.speed']);
    expect(graph.findNode(next, id)?.params).toEqual({ in_max: 50 });
  });

  it('refuses a node that cannot bridge the types', () => {
    const doc = defaultConfig();
    expect(() =>
      graph.insertBetween(doc, catalog, { type: 'brush', from: { node: 'speed', port: 'value' }, to: { node: 'motor', port: 'speed' }, x: 0, y: 0 }),
    ).toThrow(/cannot sit between/);
  });
});

describe('expert-only ports', () => {
  const ports = [
    { id: 'mask', expert: true },
    { id: 'pad0' },
    { id: 'pad1' },
  ];

  it('are hidden in Simple mode until a link uses them', () => {
    expect(visiblePorts(ports, new Set(), true).map((p) => p.id)).toEqual(['mask', 'pad0', 'pad1']);
    expect(visiblePorts(ports, new Set(), false).map((p) => p.id)).toEqual(['pad0', 'pad1']);
    expect(visiblePorts(ports, new Set(['mask']), false).map((p) => p.id)).toEqual(['mask', 'pad0', 'pad1']);
  });

  it('come last when a new module is wired automatically', () => {
    expect(firstFitting(ports, () => true)?.id).toBe('pad0');
    expect(firstFitting(ports, (p) => p.id === 'mask')?.id).toBe('mask');
  });
});

describe('node titles', () => {
  it('name the hardware a choice picks, unless the node has a label of its own', () => {
    const catalog = fixtureCatalog();
    expect(catalog.title({ id: 'b', type: 'button', params: { button: 'plus' } })).toBe('Button · PLUS');
    expect(catalog.title({ id: 'b', type: 'button' })).toBe('Button · TRIG'); // the default
    expect(catalog.title({ id: 'b', type: 'button', params: { button: 'plus' }, ui: { x: 0, y: 0, label: 'Faster' } })).toBe('Faster');
    expect(catalog.title({ id: 'm', type: 'motor' })).toBe('Motor'); // claims hardware, but picks none
  });
});

describe('firmware versions', () => {
  it('order like semver: numbers, then a pre-release before its release, build metadata ignored', async () => {
    const { compareVersions } = await import('./version');
    expect(compareVersions('0.2.0', '0.1.9')).toBe(1);
    expect(compareVersions('0.10.0', '0.9.0')).toBe(1);
    expect(compareVersions('0.1.0-test', '0.1.0')).toBe(-1);
    expect(compareVersions('0.1.0-rc.2', '0.1.0-rc.1')).toBe(1);
    expect(compareVersions('v0.1.0+3f2a', '0.1.0')).toBe(0);
    expect(compareVersions('0.1', '0.1.0')).toBe(0);
  });
});
