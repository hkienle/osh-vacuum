/** The display renderer: the device's screens drawn from a view, and the screen types by display height. */
import { describe, expect, it } from 'vitest';
import { loadScreens } from './gfx';

const lit = (px: Uint8Array | null) => (px ? px.reduce((n, p) => n + p, 0) : -1);

describe('display renderer', () => {
  it('draws a view as the device does', async () => {
    const screens = await loadScreens();
    const big = screens.render({ on: true, mode: 'screen', screen: { type: 'big', slots: ['42'] } }, 128, 64);
    expect(big).toHaveLength(128 * 64);
    expect(lit(big)).toBeGreaterThan(200);
    // off is dark; a menu draws its rows
    expect(lit(screens.render({ on: false, mode: 'screen', screen: { type: 'big', slots: ['42'] } }, 128, 64))).toBe(0);
    const menu = screens.render({ on: true, mode: 'menu', menu: { cursor: 0, editing: false, rows: [['Level', '5'], ['Close', '']] } }, 128, 64);
    expect(lit(menu)).toBeGreaterThan(100);
  });

  it('refuses sizes and views it cannot draw', async () => {
    const screens = await loadScreens();
    expect(screens.render({ on: true, mode: 'screen' }, 128, 60)).toBeNull();
    expect(screens.render({ on: true, mode: 'screen' }, 512, 64)).toBeNull();
  });

  it('offers the screen types that fit the height', async () => {
    const screens = await loadScreens();
    const small = screens.screens(32).map((t) => t.id);
    const large = screens.screens(64).map((t) => t.id);
    expect(small).toContain('lines');
    expect(large.length).toBeGreaterThan(small.length);
    expect(screens.screens(64).find((t) => t.id === 'big')).toMatchObject({ name: 'Big number', slots: expect.any(Array) });
  });
});
