/**
 * Display modules (proposal §3): the inputs follow the screens chosen (`show_if`, `names`), and the device menu's
 * warnings match the firmware's (graph/validate.c).
 */
import { describe, expect, it } from 'vitest';
import bundled from '../assets/catalog.json';
import { CatalogIndex } from './catalog';
import { addNode, emptyConfig, setParams } from './graph';
import { portName, visiblePorts } from './ports';
import { validateConfig } from './validate';
import type { ConfigDoc, NodeTypeDescriptor } from '../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);
const DISPLAY = 'drv:ssd1306_128x64';

function inputs(params: Record<string, string>, linked: string[] = []): string[] {
  const descriptor = catalog.get(DISPLAY)!;
  const values = catalog.effectiveParams({ type: DISPLAY, params });
  return visiblePorts(descriptor.inputs, new Set(linked), true, values).map((p) => `${p.id}=${p.name}`);
}

describe('display inputs', () => {
  it('show the slots of Four lines by default', () => {
    expect(inputs({})).toEqual(['line1=Line 1', 'line2=Line 2', 'line3=Line 3', 'line4=Line 4', 'bar=Bar', 'on=On']);
  });

  it('follow the screen types and add screens', () => {
    expect(inputs({ screen1: 'gauge' })).toEqual(['line1=Number', 'bar=Needle', 'on=On']);
    expect(inputs({ screen1: 'big', screen2: 'two' })).toEqual([
      'line1=Number',
      's2_1=2 · Number 1',
      's2_2=2 · Number 2',
      'show=Show screen',
      'on=On',
    ]);
  });

  it('keep a hidden input while a link uses it', () => {
    expect(inputs({ screen1: 'big' }, ['line4'])).toContain('line4=Line 4');
  });

  it('are named by the parameter value, else by their own name', () => {
    expect(portName({ name: 'Number', names: { param: 'screen1', by: { lines: 'Line 1' } } }, { screen1: 'lines' })).toBe('Line 1');
    expect(portName({ name: 'Number', names: { param: 'screen1', by: { lines: 'Line 1' } } }, { screen1: 'big' })).toBe('Number');
  });

  it('are offered by type only where they show', () => {
    const descriptor = catalog.get(DISPLAY)!;
    const screen1 = descriptor.params.find((p) => p.id === 'screen1')!;
    expect(screen1.options?.map((o) => o.v)).toContain('trend');
    const small = catalog.get('drv:ssd1306_128x32')!.params.find((p) => p.id === 'screen1')!;
    expect(small.options?.map((o) => o.v)).not.toContain('trend');
  });
});

describe('device menu warnings', () => {
  function withDisplay(): ConfigDoc {
    let doc = emptyConfig('t', 'T');
    doc = addNode(doc, catalog, { type: DISPLAY, id: 'oled', x: 0, y: 0 }).doc;
    doc = addNode(doc, catalog, { type: 'button', id: 'plus', x: 0, y: 0 }).doc;
    doc = setParams(doc, catalog, 'plus', { button: 'plus' });
    return addNode(doc, catalog, { type: 'levels', id: 'speed', x: 0, y: 0 }).doc;
  }
  const rules = (doc: ConfigDoc) => validateConfig(doc, catalog).map((p) => p.rule);

  it('warns when PLUS "pressed" is wired, as the chord fires it too', () => {
    const doc = { ...withDisplay(), links: [['plus.pressed', 'speed.up']] as ConfigDoc['links'] };
    expect(rules(doc)).toContain('menu_buttons');
    expect(rules({ ...doc, links: [['plus.click', 'speed.up']] })).not.toContain('menu_buttons');
    expect(rules({ ...doc, menu: false })).not.toContain('menu_buttons');
    expect(rules({ ...doc, nodes: doc.nodes.filter((n) => n.id !== 'oled') })).not.toContain('menu_buttons');
  });

  it('warns when the menu display is no display', () => {
    expect(rules({ ...withDisplay(), menu: { display: 'speed' } })).toContain('menu_display');
    expect(rules({ ...withDisplay(), menu: { display: 'oled' } })).not.toContain('menu_display');
  });
});
