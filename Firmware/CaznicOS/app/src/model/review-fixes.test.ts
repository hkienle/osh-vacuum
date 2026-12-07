/** M25 review fixes in the model: validation as the firmware checks it, menu display, settings labels, file errors. */
import { describe, expect, it } from 'vitest';
import bundled from '../assets/catalog.json';
import { CatalogIndex } from './catalog';
import { mergeProblems, validateConfig } from './validate';
import { removeNodes, renameNode } from './graph';
import { deriveSettings, pendingPin } from './settings';
import { parseConfigText } from './migrate';
import { reachesBeyond } from './reach';
import { defaultConfig, fixtureCatalog } from '../test/catalog-fixture';
import { ConfigDoc, ConfigNode, SettingPin, type NodeTypeDescriptor } from '../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);
const fixture = fixtureCatalog();
const doc = (nodes: ConfigDoc['nodes'], extra: Partial<ConfigDoc> = {}): ConfigDoc => ({ caznic: 1, id: 't', name: 'T', nodes, links: [], ...extra });
const node = (id: string, type: string, params: ConfigNode['params'] = {}): ConfigNode => ({ id, type, params, ui: { x: 0, y: 0 } });
const messages = (d: ConfigDoc, rule: string, limits?: Record<string, number>) =>
  validateConfig(d, catalog, limits).filter((p) => p.rule === rule).map((p) => p.msg);

describe('I2C resources as the firmware claims them (R5-8)', () => {
  it('writes addresses in hex, as the firmware and fixed template addresses do', () => {
    expect(catalog.resources(node('air', 'drv:sht40'))).toEqual(['i2c:-1:0x44']);
    expect(catalog.resources(node('imu', 'drv:bno085', { addr: '0x4b', mux_ch: 2 }))).toEqual(['i2c:2:0x4B']);
  });

  it('reports a module on the main segment and one behind a channel at the same address', () => {
    const mux = { i2c: { mux: '0x70' } };
    expect(messages(doc([node('a', 'drv:sht40'), node('b', 'drv:sht40', { mux_ch: 2 })], mux), 'resource')).toEqual([
      'I2C address 0x44 on channel 2 is already used by "SHT40"',
    ]);
    expect(messages(doc([node('a', 'drv:sht40', { mux_ch: 1 }), node('b', 'drv:sht40', { mux_ch: 2 })], mux), 'resource')).toEqual([]);
    expect(messages(doc([node('a', 'drv:sht40', { mux_ch: 2 }), node('b', 'drv:sht40', { mux_ch: 2 })], mux), 'resource')).toHaveLength(1);
  });
});

describe('custom block limits (R5-8)', () => {
  it('lets a native package run once', () => {
    const twice = doc([node('imu', 'drv:bno085'), node('imu2', 'drv:bno085', { addr: '0x4B' })]);
    expect(messages(twice, 'limits')).toEqual(['BNO085 runs natively and can be used once']);
  });

  it('counts blocks and packages against the limits the device reports', () => {
    const two = doc([node('imu', 'drv:bno085'), node('fusion', 'drv:icm20948_fusion')]);
    expect(messages(two, 'limits')).toEqual([]);
    expect(messages(two, 'limits', { code_nodes: 1 })).toEqual(['More than 1 custom blocks (2)']);
    expect(messages(two, 'limits', { code_packages: 1 })).toEqual(['More than 1 different custom blocks (2)']);
  });
});

describe('problems in plain words (R7-16, R2-8, R2-10)', () => {
  const base = defaultConfig();

  it('says wires and names modules by their title', () => {
    const fanIn = { ...base, links: [...base.links, ['plus.down', 'brush.on']] as [string, string][] };
    const found = validateConfig(fanIn, fixture).filter((p) => p.rule === 'fan_in');
    expect(found.map((p) => p.msg)).toEqual(['Brush › on has 2 wires (only one allowed)']);
    const typed = doc([node('pick', 'ctl_choice'), node('brush', 'brush')], { links: [['pick.text', 'brush.on']] });
    expect(messages(typed, 'type')).toEqual(['Dashboard choice › Option (text) cannot feed Brush › On (bool)']);
  });

  it('names Remember as a way to break a loop', () => {
    const loop = { ...base, nodes: [...base.nodes, node('m', 'map_range')], links: [['m.out', 'm.in']] as [string, string][] };
    expect(validateConfig(loop, fixture).find((p) => p.rule === 'cycle')?.msg).toBe('Feedback loop without a "Previous value" or "Remember" module');
  });

  it('warns about PLUS or MINUS "Down" as well as "Pressed" when the device menu can open', () => {
    const screen = doc(
      [node('plus', 'button', { button: 'plus' }), node('oled', 'drv:ssd1306_128x64'), node('speed', 'levels')],
      { links: [['plus.down', 'speed.up'], ['plus.click', 'speed.down']] },
    );
    const warned = validateConfig(screen, catalog).filter((p) => p.rule === 'menu_buttons');
    expect(warned.map((p) => p.port)).toEqual(['down']);
    expect(warned[0]!.msg).toMatch(/^PLUS and MINUS held for 2 s open the device menu, and Button · PLUS › .+ fires then too: use Click$/);
  });
});

describe('the device menu follows its display (R5-9)', () => {
  const withMenu = doc([node('oled', 'drv:ssd1306_128x64'), node('small', 'drv:ssd1306_128x32')], { menu: { display: 'oled' } });

  it('is renamed with it', () => {
    expect(renameNode(withMenu, 'oled', { id: 'screen' }).menu).toEqual({ display: 'screen' });
  });

  it('goes back to the first display when its display is removed, and keeps "off"', () => {
    expect(removeNodes(withMenu, ['oled']).menu).toBeUndefined();
    expect(removeNodes(withMenu, ['small']).menu).toEqual({ display: 'oled' });
    expect(removeNodes({ ...withMenu, menu: false }, ['oled']).menu).toBe(false);
  });
});

describe('settings (R5-2, finding 15)', () => {
  it('knows a pin that only the unsaved changes add', () => {
    const stored = { ...defaultConfig(), settings: [{ node: 'speed', param: 'levels' }] };
    const working = { ...stored, settings: [...stored.settings, { node: 'motor', param: 'max_speed' }] };
    expect(pendingPin(working, stored, 'motor.max_speed')).toBe(true);
    expect(pendingPin(working, stored, 'speed.levels')).toBe(false);
    expect(pendingPin(working, null, 'motor.max_speed')).toBe(false);
  });

  it('gives settings with the same name their module, unless they have a label', () => {
    const d = {
      ...defaultConfig(),
      nodes: [...defaultConfig().nodes, node('fast', 'levels')],
      settings: [{ node: 'speed', param: 'levels' }, { node: 'fast', param: 'levels' }, { node: 'motor', param: 'max_speed' }],
    };
    const labels = deriveSettings(d, fixture).flatMap((g) => g.fields.map((f) => f.label));
    expect(labels).toEqual(['Speed · Levels', 'Levels · Levels', 'Maximum speed']);
    const labelled = { ...d, settings: [{ node: 'speed', param: 'levels', label: 'Steps' }, { node: 'fast', param: 'levels' }] };
    expect(deriveSettings(labelled, fixture).flatMap((g) => g.fields.map((f) => f.label))).toEqual(['Steps', 'Levels']);
  });
});

describe('opening a file that is no configuration (R7)', () => {
  it('says so plainly in Simple mode and adds the parser\'s words for Expert and AI clients', () => {
    expect(() => parseConfigText('{oops', { detail: false })).toThrow(/^This file is not a CaznicOS configuration\.$/);
    expect(() => parseConfigText('{"hello": 1}', { detail: false })).toThrow(/^This file is not a CaznicOS configuration\.$/);
    expect(() => parseConfigText('{oops')).toThrow(/^This file is not a CaznicOS configuration: /);
  });
});

describe('the document schema (R5-11 of the format)', () => {
  it('reads a module without a position and keeps unknown fields of a pin', () => {
    expect(ConfigNode.parse({ id: 'a', type: 'motor', ui: { label: 'Fan' } }).ui).toEqual({ x: 0, y: 0, label: 'Fan' });
    expect(SettingPin.parse({ node: 'a', param: 'b', future: 1 })).toEqual({ node: 'a', param: 'b', future: 1 });
  });
});

describe('what arming covers', () => {
  it('counts actuators and modules that send commands, not displays or sensors', () => {
    const beyond = (type: string) => reachesBeyond(catalog.get(type));
    expect(['drv:modbus_relay4', 'drv:pca9685_servo', 'drv:mhz19'].map(beyond)).toEqual([true, true, true]);
    expect(['motor', 'drv:sht40', 'drv:ssd1306_spi_128x64'].map(beyond)).toEqual([false, false, false]);
  });
});

describe('app and device problems', () => {
  it('shows a problem the app found once, in its own words, and keeps what only the device found', () => {
    const local = [{ rule: 'menu_buttons', severity: 'warning' as const, node: 'b1', port: 'pressed', msg: 'Button PLUS "Pressed" also fires' }];
    const device = [
      { rule: 'menu_buttons', severity: 'warning' as const, node: 'b1', port: 'pressed', msg: '"b1.pressed" also reacts' },
      { rule: 'resource', severity: 'error' as const, node: 'oled', msg: 'only the device knows' },
      { rule: 'resource', severity: 'error' as const, node: 'oled', msg: 'only the device knows' },
    ];
    expect(mergeProblems(local, device).map((p) => p.msg)).toEqual(['Button PLUS "Pressed" also fires', 'only the device knows']);
  });
});
