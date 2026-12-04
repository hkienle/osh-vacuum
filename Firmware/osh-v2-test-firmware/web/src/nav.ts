import { createStore } from './lib/mini';
import { loadRaw, save } from './lib/local';

export type View = 'board' | 'flows' | 'setup';
export type Flow = 'check' | 'vac' | 'steps';

const VIEWS: View[] = ['board', 'flows', 'setup'];
const FLOWS: Flow[] = ['check', 'vac', 'steps'];
const pick = <T extends string>(v: unknown, list: T[], d: T): T => (list.includes(v as T) ? (v as T) : d);

/**
 * sel: inspector key ('' = nothing), e.g. "bat", "motsig", "dev:imu".
 * pin: connector ref shown in the pinout modal ('' = closed, not persisted).
 * recent: last used inspector keys (newest first).
 */
export const nav = createStore(
  {
    view: pick(loadRaw<string>('view', 'board'), VIEWS, 'board'),
    sel: loadRaw<string>('sel', ''),
    flow: pick(loadRaw<string>('flow', 'check'), FLOWS, 'check'),
    logOpen: loadRaw<boolean>('logOpen', false),
    recent: loadRaw<string[]>('recent', []),
    pin: '',
  },
  (v) => {
    save('view', v.view);
    save('sel', v.sel);
    save('flow', v.flow);
    save('logOpen', v.logOpen);
    save('recent', v.recent);
  },
);

/** Select an inspector key (and remember it as recently used). */
export function select(sel: string) {
  const v = nav.get();
  const recent = sel ? [sel, ...v.recent.filter((r) => r !== sel)].slice(0, 6) : v.recent;
  nav.set({ sel, recent });
}

export const openComp = (sel: string) => {
  nav.set({ view: 'board' });
  select(sel);
};

export const openPinout = (ref: string) => nav.set({ pin: ref });
