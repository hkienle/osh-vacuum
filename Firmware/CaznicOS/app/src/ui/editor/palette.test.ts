import { describe, expect, it } from 'vitest';
import bundled from '../../assets/catalog.json';
import { busEntries } from './Palette';
import { CatalogIndex } from '../../model/catalog';
import { declareMux, emptyConfig } from '../../model/graph';
import { validateConfig } from '../../model/validate';
import type { ConfigDoc, NodeTypeDescriptor } from '../../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);

function docWith(nodes: ConfigDoc['nodes']): ConfigDoc {
  return { ...emptyConfig('test', 'Test'), nodes };
}

describe('"On the bus" entries', () => {
  it('turns the driver ids of a scan into modules at the found address', () => {
    const entries = busEntries([{ addr: '0x44', matches: ['sht40'] }], catalog, docWith([]));
    expect(entries).toEqual([expect.objectContaining({ params: { addr: '0x44' }, where: '0x44' })]);
    expect(entries[0]!.descriptor.type).toBe('drv:sht40');
  });

  it('carries the multiplexer channel, so two equal sensors can be told apart', () => {
    const found = [
      { addr: '0x10', mux_ch: 0, matches: ['veml7700'] },
      { addr: '0x10', mux_ch: 1, matches: ['veml7700'] },
    ];
    const entries = busEntries(found, catalog, docWith([{ id: 'light', type: 'drv:veml7700', params: { addr: '0x10', mux_ch: 0 } }]));
    expect(entries.map((e) => [e.params, e.where])).toEqual([[{ addr: '0x10', mux_ch: 1 }, '0x10 · ch 1']]);
  });

  it('offers every driver for the address when the device names no match', () => {
    const types = busEntries([{ addr: '0x3c', matches: [] }], catalog, docWith([])).map((e) => e.descriptor.type);
    expect(types.length).toBeGreaterThan(0);
    expect(types.every((t) => t.startsWith('drv:'))).toBe(true);
  });
});

describe('multiplexer declaration', () => {
  const behind = docWith([{ id: 'light_2', type: 'drv:veml7700', params: { mux_ch: 1 } }]);

  it('declares the multiplexer the scan found when a module sits behind a channel', () => {
    expect(behind.i2c?.mux).toBeUndefined();
    expect(validateConfig(behind, catalog).map((p) => p.rule)).toContain('i2c_mux');
    const declared = declareMux(behind, catalog, '0x71');
    expect(declared.i2c?.mux).toBe('0x71');
    expect(validateConfig(declared, catalog).map((p) => p.rule)).not.toContain('i2c_mux');
    expect(declareMux(behind, catalog).i2c?.mux).toBe('0x70'); // no scan yet: the PCA9546 default
  });

  it('leaves documents alone that need no multiplexer or declare one already', () => {
    const direct = docWith([{ id: 'light', type: 'drv:veml7700' }]);
    expect(declareMux(direct, catalog, '0x70')).toBe(direct);
    const own = { ...behind, i2c: { mux: '0x72' } };
    expect(declareMux(own, catalog, '0x70')).toBe(own);
  });
});
