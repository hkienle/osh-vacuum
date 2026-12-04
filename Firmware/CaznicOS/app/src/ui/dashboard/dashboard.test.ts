import { describe, expect, it } from 'vitest';
import type { ConfigDoc, NodeTypeDescriptor, SysFrame } from '../../protocol/messages';
import { CatalogIndex } from '../../model/catalog';
import { FIXTURE_DESCRIPTORS, defaultConfig } from '../../test/catalog-fixture';
import { deriveCards, widgetOf } from './derive';
import { boardUsage, placesForResource, ringState } from './board/usage';
import { averageColour, interactiveParts } from './board/BoardView';
import { padCount } from './widgets/touchpad';
import { sparkPoints } from './widgets/spark';

const driver = (type: string, extra: Partial<NodeTypeDescriptor>): NodeTypeDescriptor =>
  ({
    type,
    rev: 1,
    name: type.slice(4).toUpperCase(),
    category: 'device',
    summary: '',
    source: 'driver',
    inputs: [],
    outputs: [],
    params: [{ id: 'addr', name: 'Address', type: 'addr', default: '0x44' }],
    resources: ['i2c:{mux_ch}:{addr}'],
    driver: { id: type.slice(4), version: '1.0.0', kind: 'sensor', i2c: { addr: ['0x44'] } },
    ...extra,
  }) as NodeTypeDescriptor;

const SHT40 = driver('drv:sht40', {
  outputs: [
    { id: 'temperature', name: 'Temperature', type: 'num', unit: '°C', range: [-40, 125], widget: 'thermo' },
    { id: 'humidity', name: 'Humidity', type: 'num', unit: '%', range: [0, 100], widget: 'bar' },
  ],
});
const IMU = driver('drv:icm20948', {
  outputs: [
    { id: 'pitch', name: 'Pitch', type: 'num', unit: '°' },
    { id: 'roll', name: 'Roll', type: 'num', unit: '°' },
    { id: 'moving', name: 'Moving', type: 'bool' },
  ],
  dashboard: { widget: 'imu', ports: { pitch: 'pitch', roll: 'roll' } },
});

const LIGHT = driver('drv:veml7700', {
  outputs: [
    { id: 'lux', name: 'Illuminance', type: 'num', unit: 'lx' },
    { id: 'raw', name: 'Raw count', type: 'num', expert: true },
  ],
});

const catalog = new CatalogIndex([...FIXTURE_DESCRIPTORS, SHT40, IMU, LIGHT]);

function withModules(): ConfigDoc {
  const doc = defaultConfig();
  doc.nodes.push(
    { id: 'imu', type: 'drv:icm20948', params: { addr: '0x44', mux_ch: 1 }, ui: { x: 900, y: 400 } },
    { id: 'climate', type: 'drv:sht40', ui: { x: 900, y: 100 } },
  );
  return doc;
}

describe('dashboard cards', () => {
  it('builds cards for modules only, in canvas order', () => {
    const cards = deriveCards(withModules(), catalog, true);
    expect(cards.map((c) => c.node)).toEqual(['climate', 'imu']);
  });

  it('uses port hints and the driver address', () => {
    const [climate] = deriveCards(withModules(), catalog, true);
    expect(climate!.ports.map((p) => [p.key, p.widget])).toEqual([
      ['climate.temperature', 'thermo'],
      ['climate.humidity', 'bar'],
    ]);
    expect(climate!.address).toBe('0x44');
    expect(climate!.size).toBe(1);
  });

  it('replaces port widgets with a composite widget', () => {
    const imu = deriveCards(withModules(), catalog, true)[1]!;
    expect(imu.composite).toMatchObject({ widget: 'imu', ports: { pitch: 'imu.pitch', roll: 'imu.roll' } });
    expect(imu.ports).toEqual([]);
  });

  it('leaves expert-only outputs out in Simple mode unless a link uses them', () => {
    const doc = withModules();
    doc.nodes.push({ id: 'light', type: 'drv:veml7700', ui: { x: 900, y: 700 } });
    const keys = (expert: boolean) => deriveCards(doc, catalog, expert).find((c) => c.node === 'light')!.ports.map((p) => p.key);
    expect(keys(true)).toEqual(['light.lux', 'light.raw']);
    expect(keys(false)).toEqual(['light.lux']);
    doc.links.push(['light.raw', 'motor.speed']);
    expect(keys(false)).toEqual(['light.lux', 'light.raw']);
  });

  it('falls back to value for unknown hints and picks defaults by type', () => {
    expect(widgetOf({ id: 'x', name: 'X', type: 'num', widget: 'hologram' })).toBe('value');
    expect(widgetOf({ id: 'x', name: 'X', type: 'bool' })).toBe('toggle');
    expect(widgetOf({ id: 'x', name: 'X', type: 'color' })).toBe('color');
  });
});

describe('board usage', () => {
  it('maps resources to board places', () => {
    expect(placesForResource('motor')).toEqual(['J20', 'J61']);
    expect(placesForResource('btn:plus')).toEqual(['J51', 'SW51']);
    expect(placesForResource('led:0+10')).toEqual(['J60']);
    expect(placesForResource('i2c:none:68')).toEqual(['J62', 'J63', 'J64', 'J65']);
    expect(placesForResource('spi:cs:io10')).toEqual(['J40']);
    expect(placesForResource('uart:j40')).toEqual(['J40']);
    expect(placesForResource('pin:io2')).toEqual(['J40']);
  });

  it('lists a J40 display once with both of its pins', () => {
    const tft = driver('drv:tft', { params: [], resources: ['spi:cs:io10', 'pin:io2'] });
    const doc = defaultConfig();
    doc.nodes.push({ id: 'tft', type: 'drv:tft', ui: { x: 0, y: 0 } });
    const usage = boardUsage(doc, new CatalogIndex([...FIXTURE_DESCRIPTORS, tft]));
    expect(usage.get('J40')).toEqual([expect.objectContaining({ node: 'tft', resources: ['spi:cs:io10', 'pin:io2'] })]);
  });

  it('shows the unfitted J40 in Simple mode only when a module uses it', () => {
    const refs = (expert: boolean, doc: ConfigDoc, index = catalog) => interactiveParts(expert, boardUsage(doc, index)).map((p) => p.ref);
    expect(refs(false, defaultConfig())).not.toContain('J40');
    expect(refs(true, defaultConfig())).toContain('J40');
    const air = driver('drv:air', { params: [], resources: ['uart:j40'] });
    const doc = defaultConfig();
    doc.nodes.push({ id: 'air', type: 'drv:air', ui: { x: 0, y: 0 } });
    expect(refs(false, doc, new CatalogIndex([...FIXTURE_DESCRIPTORS, air]))).toContain('J40');
  });

  it('lists the nodes on each place', () => {
    const usage = boardUsage(withModules(), catalog);
    expect(usage.get('J50')?.map((u) => u.node)).toEqual(['trig']);
    expect(usage.get('J63')?.map((u) => u.node)).toEqual(['imu', 'climate']);
    expect(usage.get('J22')?.[0]?.title).toBe('Brush');
  });

  it('ranks fault over activity over use', () => {
    const usage = boardUsage(defaultConfig(), catalog);
    const sys = {
      t: 'sys',
      ms: 0,
      preview: false,
      safety: { state: 'ok', faults: [], armed: false, stopped: false },
      motor: 'running',
      rails: { brush: false },
    } as SysFrame;
    const base = { usage, status: {}, sys, buttons: {}, ledsLit: false };
    expect(ringState('J20', base)).toBe('active');
    expect(ringState('J22', base)).toBe('used');
    expect(ringState('J53', base)).toBe('none');
    expect(ringState('J10', { ...base, sys: { ...sys, bat: { v: 24, i: 1, src: 'bat' } } })).toBe('used');
    expect(ringState('SW50', { ...base, buttons: { trig: true } })).toBe('active');
    expect(ringState('J20', { ...base, sys: { ...sys, safety: { ...sys.safety, faults: ['overcurrent'] } } })).toBe('fault');
    expect(ringState('J22', { ...base, status: { brush: { id: 'brush', state: 'error', resources: [] } } })).toBe('fault');
  });
});

describe('widget helpers', () => {
  it('averages lit pixels and ignores dark ones', () => {
    expect(averageColour(['#000000', '#000000'])).toBeNull();
    expect(averageColour(['#FF0000', '#000000'])?.colour).toBe('rgb(255 0 0)');
  });

  it('counts touch pads from the mask range', () => {
    expect(padCount([0, 4095])).toBe(12);
    expect(padCount([0, 255])).toBe(8);
    expect(padCount(undefined)).toBe(12);
  });

  it('draws a spark line only with two or more samples', () => {
    expect(sparkPoints([0], [1], 0)).toBe('');
    expect(sparkPoints([0, 10_000], [0, 1], 10_000).split(' ')).toHaveLength(2);
  });
});
