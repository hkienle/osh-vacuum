/** The workspace memory: the last tab and each configuration's canvas view, kept across reloads. */
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { getState, initialState, patch, useStore } from './store';
import { rememberView, restoreWorkspace, viewOf, watchWorkspace } from './workspace';

function memoryPrefs(initial: Record<string, unknown> = {}) {
  const values = new Map(Object.entries(initial));
  return { values, get: async <T,>(key: string) => values.get(key) as T | undefined, set: async (key: string, value: unknown) => void values.set(key, value) };
}

describe('workspace', () => {
  beforeEach(() => {
    vi.useFakeTimers();
    useStore.setState(initialState());
  });
  afterEach(() => vi.useRealTimers());

  it('restores the tab and the views it can read, and skips damaged entries', async () => {
    await restoreWorkspace(
      memoryPrefs({
        'ui.tab': 'settings',
        'editor.views': { bench: { x: 10, y: -4, zoom: 1.5 }, broken: { x: '1', y: 0, zoom: 1 }, flat: { x: 0, y: 0, zoom: 0 } },
      }),
    );
    expect(getState().ui.tab).toBe('settings');
    expect(viewOf('bench')).toEqual({ x: 10, y: -4, zoom: 1.5 });
    expect(viewOf('broken')).toBeUndefined();
    expect(viewOf('flat')).toBeUndefined();
  });

  it('ignores a tab it does not know', async () => {
    await restoreWorkspace(memoryPrefs({ 'ui.tab': 'nowhere' }));
    expect(getState().ui.tab).toBe('dashboard');
  });

  it('stores the tab when it changes and the views shortly after a move, keeping the most recent ones', async () => {
    const prefs = memoryPrefs();
    await restoreWorkspace(prefs);
    const stop = watchWorkspace();
    patch('ui', { tab: 'configuration' });
    expect(prefs.values.get('ui.tab')).toBe('configuration');

    for (let n = 0; n < 30; n++) rememberView(`cfg-${n}`, { x: n, y: 0, zoom: 1 });
    expect(prefs.values.has('editor.views')).toBe(false); // not on every move
    vi.advanceTimersByTime(1000);
    const views = prefs.values.get('editor.views') as Record<string, unknown>;
    expect(Object.keys(views)).toHaveLength(24);
    expect(views['cfg-0']).toBeUndefined();
    expect(views['cfg-29']).toEqual({ x: 29, y: 0, zoom: 1 });
    stop();
  });
});
