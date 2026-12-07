/**
 * The editor's pure helpers behind the M25 review fixes: where a new module goes, where a menu opens, the phone's
 * first view, when Simple mode may rename a module's id, and the I2C address in words and in a clash.
 */
import { describe, expect, it } from 'vitest';
import bundled from '../../assets/catalog.json';
import { CatalogIndex } from '../../model/catalog';
import { emptyConfig } from '../../model/graph';
import type { ConfigDoc, NodeTypeDescriptor } from '../../protocol/messages';
import { freeSpot, type Box } from './add';
import { placeInWindow } from './in-window';
import { addressClash, fitOptions, i2cClaim, idMayFollowLabel, initialFitOptions, minimapShown, resourceLabel } from './graph-view';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);

function docWith(nodes: ConfigDoc['nodes'], id = 'test'): ConfigDoc {
  return { ...emptyConfig(id, 'Test'), nodes };
}

const clear = (a: Box, b: Box) => a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;

describe('placing a new module', () => {
  const size = { w: 208, h: 140 };

  it('takes the spot asked for when it is free', () => {
    expect(freeSpot({ x: 100, y: 100 }, size, [])).toEqual({ x: 100, y: 100 });
  });

  it('moves clear of a module of any height, not onto its lower half', () => {
    const tall: Box = { x: 100, y: 100, w: 272, h: 420 };
    const at = freeSpot({ x: 120, y: 300 }, size, [tall]);
    expect(clear({ ...at, ...size }, tall)).toBe(true);
  });

  it('prefers a free spot in view over a nearer one outside it', () => {
    const blocker: Box = { x: 0, y: 0, w: 208, h: 140 };
    const view: Box = { x: 0, y: 0, w: 600, h: 400 };
    const at = freeSpot({ x: 0, y: 0 }, size, [blocker], view);
    expect(at.x >= 0 && at.y >= 0 && at.x + size.w <= 600 && at.y + size.h <= 400).toBe(true);
    expect(clear({ ...at, ...size }, blocker)).toBe(true);
  });

  it('never lands two modules on each other when added one after the other', () => {
    const boxes: Box[] = [];
    for (let i = 0; i < 6; i++) boxes.push({ ...freeSpot({ x: 300, y: 200 }, size, boxes), ...size });
    for (const [i, a] of boxes.entries()) for (const b of boxes.slice(i + 1)) expect(clear(a, b)).toBe(true);
  });
});

describe('a menu opened at the pointer', () => {
  const win = { width: 390, height: 844 };

  it('opens down-right of the pointer where it fits', () => {
    expect(placeInWindow({ x: 20, y: 30 }, { width: 200, height: 300 }, win)).toEqual({ left: 20, top: 30 });
  });

  it('opens up or left of the pointer near the far edges', () => {
    expect(placeInWindow({ x: 380, y: 800 }, { width: 200, height: 300 }, win)).toEqual({ left: 180, top: 500 });
  });

  it('stays inside a window narrower than up-or-left allows', () => {
    const at = placeInWindow({ x: 150, y: 400 }, { width: 340, height: 300 }, win);
    expect(at.left).toBeGreaterThanOrEqual(8);
    expect(at.left + 340).toBeLessThanOrEqual(390 - 8);
  });
});

describe('framing the canvas', () => {
  it('keeps the overview map free on a wide screen in Expert mode', () => {
    expect(minimapShown(true, false)).toBe(true);
    expect(fitOptions(true).padding.bottom).toBeGreaterThanOrEqual(100 + 2 * 15);
  });

  it('shows no overview map on a phone or in Simple mode', () => {
    expect(minimapShown(true, true)).toBe(false);
    expect(minimapShown(false, false)).toBe(false);
  });

  it('frames the modules no smaller than 60 % on a phone', () => {
    expect(initialFitOptions(false, true)).toMatchObject({ minZoom: 0.6 });
    expect(initialFitOptions(false, false)).not.toHaveProperty('minZoom');
  });
});

describe('renaming in Simple mode', () => {
  const sensor = { id: 'sensor', type: 'const_num' };

  it('keeps the id of a module the device has stored', () => {
    const stored = docWith([sensor]);
    expect(idMayFollowLabel(stored, docWith([sensor]), 'sensor')).toBe(false);
  });

  it('lets the id follow the label for a module added in the unsaved changes', () => {
    const stored = docWith([sensor]);
    expect(idMayFollowLabel(stored, docWith([sensor, { id: 'speed', type: 'const_num' }]), 'speed')).toBe(true);
    expect(idMayFollowLabel(null, docWith([sensor]), 'sensor')).toBe(true);
  });

  it('keeps the id of a module with set values on the device', () => {
    expect(idMayFollowLabel(null, docWith([sensor]), 'sensor', { 'sensor.value': 3 })).toBe(false);
  });

  it('judges a stored configuration only for itself, not for another one', () => {
    expect(idMayFollowLabel(docWith([sensor], 'other'), docWith([sensor]), 'sensor')).toBe(true);
  });
});

describe('what a module uses, in words', () => {
  it('reads addresses in decimal and hex alike', () => {
    expect(i2cClaim('i2c:-1:105')).toEqual({ channel: null, addr: 0x69 });
    expect(i2cClaim('i2c:-1:0x69')).toEqual({ channel: null, addr: 0x69 });
    expect(i2cClaim('i2c:2:0x40')).toEqual({ channel: 2, addr: 0x40 });
    expect(i2cClaim('motor')).toBeNull();
  });

  it('names each kind of resource', () => {
    expect(resourceLabel('i2c:-1:105')).toBe('I2C 0x69');
    expect(resourceLabel('i2c:2:0x40')).toBe('I2C 0x40 · mux channel 2');
    expect(resourceLabel('btn:trig')).toBe('Button TRIG');
    expect(resourceLabel('led:0+8')).toBe('LED pixels 0–7');
    expect(resourceLabel('spi:cs:io10')).toBe('J40 chip select IO10');
    expect(resourceLabel('statled')).toBe('Status LED');
  });
});

describe('an I2C address clash', () => {
  const servo = (id: string, addr: string, mux_ch?: number) => ({ id, type: 'drv:pca9685_servo', params: { addr, ...(mux_ch === undefined ? {} : { mux_ch }) } });

  it('is found between two modules at one address on one bus', () => {
    const doc = docWith([servo('a', '0x40'), servo('b', '0x40')]);
    expect(addressClash(doc, catalog, 'b')).toEqual({ addr: 0x40, with: 'a' });
  });

  it('is none at different addresses or on different multiplexer channels', () => {
    expect(addressClash(docWith([servo('a', '0x40'), servo('b', '0x41')]), catalog, 'b')).toBeNull();
    const muxed = { ...docWith([servo('a', '0x40', 0), servo('b', '0x40', 1)]), i2c: { mux: '0x70' } };
    expect(addressClash(muxed, catalog, 'b')).toBeNull();
  });
});
