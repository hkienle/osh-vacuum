import { useSyncExternalStore } from 'react';
import { loadRaw, save } from './lib/local';

export type ThemePref = 'auto' | 'light' | 'dark';
export type Theme = 'light' | 'dark';

const mq = window.matchMedia('(prefers-color-scheme: dark)');
let pref: ThemePref = loadRaw<ThemePref>('theme', 'auto');
const subs = new Set<() => void>();

function apply() {
  if (pref === 'auto') delete document.documentElement.dataset.theme;
  else document.documentElement.dataset.theme = pref;
  subs.forEach((f) => f());
}
apply();
mq.addEventListener('change', () => subs.forEach((f) => f()));

export const effectiveTheme = (): Theme => (pref === 'auto' ? (mq.matches ? 'dark' : 'light') : pref);

export function toggleTheme() {
  const next: Theme = effectiveTheme() === 'dark' ? 'light' : 'dark';
  // Back to "auto" when the choice equals the system setting.
  pref = next === (mq.matches ? 'dark' : 'light') ? 'auto' : next;
  save('theme', pref);
  apply();
}

export function useTheme(): Theme {
  return useSyncExternalStore((f) => {
    subs.add(f);
    return () => subs.delete(f);
  }, effectiveTheme);
}

export const cssVar = (name: string) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();
