// Shared live controls: switches (with confirmation), LED strip model, buttons.
import { useEffect, useRef, useState } from 'react';
import { getState, useStore } from './store';
import { cmd } from './net/bridge';
import type { BtnName, SwName } from './proto';
import { createStore } from './lib/mini';
import { Toggle } from './ui/basic';
import { SW_TIP, since, swClick, tip } from './lib/tips';

// ---------- switches ----------

export type PowerSw = Exclude<SwName, 'stat'>;

export const SWITCHES: { name: PowerSw; label: string; pin: string; title: string; danger?: boolean }[] = [
  { name: '3v3ext', label: '3V3_EXT', pin: 'IO1', title: 'AP2553 U16 · 0,25–0,31 A · Qwiic, I2C-Pull-ups, NTC' },
  { name: '5vext', label: '5V_EXT', pin: 'IO3', title: 'AP2553 U17 · 1,16–1,34 A · LED J60, J40.1' },
  { name: 'mot', label: 'MOT', pin: 'IO42', title: 'LM74502 → J20 + V_MOT + D23', danger: true },
  { name: 'brush', label: 'BRUSH', pin: 'IO45', title: 'AOD409 → J22 + D28', danger: true },
];

const baseline: Record<string, { i: number; ts: number }> = {};
/** When a switch was last switched from this UI (for tooltips). */
export const switchedAt: Partial<Record<SwName, number>> = {};

export async function setSwitch(name: SwName, on: boolean, extra: Record<string, unknown> = {}) {
  switchedAt[name] = Date.now();
  const i = getState().tel?.bat.i;
  if (typeof i === 'number') baseline[name] = { i, ts: Date.now() };
  return cmd('sw', { name, on, ...extra });
}

/** Current change since this switch was last switched (≤ 60 s), or null. */
export function useSwitchDelta(name: PowerSw): number | null {
  const i = useStore((s) => s.tel?.bat.i);
  const b = baseline[name];
  return b && typeof i === 'number' && Date.now() - b.ts < 60000 ? i - b.i : null;
}

/** MOT/BRUSH need a second click when a battery is connected. */
export const needsConfirm = (name: PowerSw) => (name === 'mot' || name === 'brush') && getState().tel?.bat.src === 'bat';

/** Switch state + toggle with confirmation. `armed` is true between the first and the confirming click. */
export function usePowerSwitch(name: PowerSw) {
  const on = useStore((s) => s.tel?.sw[name] ?? false);
  const [busy, setBusy] = useState(false);
  const [armed, setArmed] = useState(false);
  const timer = useRef<number>();
  useEffect(() => () => window.clearTimeout(timer.current), []);
  useEffect(() => {
    if (on) setArmed(false);
  }, [on]);
  const toggle = async () => {
    if (!on && needsConfirm(name) && !armed) {
      setArmed(true);
      window.clearTimeout(timer.current);
      timer.current = window.setTimeout(() => setArmed(false), 3000);
      return;
    }
    setArmed(false);
    setBusy(true);
    await setSwitch(name, !on);
    setBusy(false);
  };
  return { on, busy, armed, toggle };
}

export function PowerToggle({ name }: { name: PowerSw }) {
  const s = usePowerSwitch(name);
  const def = SWITCHES.find((x) => x.name === name)!;
  return (
    <span className={`ptoggle ${s.armed ? 'armed' : ''}`}>
      {s.armed && <span className="ptoggle-hint">Akku! nochmal</span>}
      <Toggle on={s.on} busy={s.busy} lvl={s.armed ? 'warn' : undefined} label={def.label} title={tip(SW_TIP[name], `Zustand: ${s.on ? 'an' : 'aus'}`, since(switchedAt[name]), swClick(name, s.armed))} onChange={() => void s.toggle()} />
    </span>
  );
}

// ---------- buttons ----------

export const BUTTONS: { name: BtnName; label: string; pin: string; refs: string[] }[] = [
  { name: 'trig', label: 'TRIG', pin: 'IO14', refs: ['SW50', 'J50'] },
  { name: 'plus', label: 'PLUS', pin: 'IO15', refs: ['SW51', 'J51'] },
  { name: 'minus', label: 'MINUS', pin: 'IO21', refs: ['SW52', 'J52'] },
  { name: 'boot', label: 'BOOT', pin: 'IO0', refs: ['SW2'] },
];

// ---------- LED strip (local model; the board does not report pixel colors) ----------

export type WsMode = 'off' | 'fill' | 'px' | 'chase' | 'rainbow' | 'test';
export const wsModel = createStore({ mode: 'off' as WsMode, fill: 'ff6000', paint: '00a0ff', px: {} as Record<number, string>, t0: Date.now() });

export async function wsCmd(args: Record<string, unknown>) {
  const r = await cmd('ws', args);
  if (!r.ok) return r;
  const m = args.mode as WsMode | undefined;
  const cur = wsModel.get();
  if (m === 'off') wsModel.set({ mode: 'off', px: {} });
  else if (m === 'fill') wsModel.set({ mode: 'fill', fill: String(args.rgb), px: {} });
  else if (m === 'px') wsModel.set({ mode: 'px', px: { ...(cur.mode === 'px' || cur.mode === 'fill' ? expand(cur) : {}), [Number(args.i)]: String(args.rgb) } });
  else if (m) wsModel.set({ mode: m, t0: Date.now() });
  return r;
}

function expand(m: ReturnType<typeof wsModel.get>): Record<number, string> {
  if (m.mode !== 'fill') return m.px;
  const n = getState().tel?.ws.n ?? 0;
  return Object.fromEntries(Array.from({ length: n }, (_, i) => [i, m.fill]));
}

export function useTicker(active: boolean, ms = 100) {
  const [, set] = useState(0);
  useEffect(() => {
    if (!active) return;
    const t = setInterval(() => set((x) => x + 1), ms);
    return () => clearInterval(t);
  }, [active, ms]);
}

export function pixelColor(m: ReturnType<typeof wsModel.get>, i: number, n: number): string | null {
  const t = (Date.now() - m.t0) / 1000;
  switch (m.mode) {
    case 'off': return null;
    case 'fill': return '#' + m.fill;
    case 'px': return m.px[i] ? '#' + m.px[i] : null;
    case 'rainbow': return `hsl(${((i / Math.max(1, n)) * 360 + t * 90) % 360} 100% 50%)`;
    case 'chase': return Math.floor(t * 10) % n === i ? '#' + m.fill : null;
    case 'test': return ['#ff0000', '#00ff00', '#0000ff', '#ffffff'][Math.floor(t) % 4] ?? null;
  }
}

/** Pixel colors for rendering; animated modes tick at 10 Hz. */
export function usePixels(): { colors: (string | null)[]; bright: number; pwr: boolean } {
  const n = useStore((s) => s.tel?.ws.n ?? 0);
  const bright = useStore((s) => s.tel?.ws.bright ?? 0);
  const pwr = useStore((s) => s.tel?.sw['5vext'] ?? false);
  const m = wsModel.use((v) => v);
  useTicker(m.mode === 'rainbow' || m.mode === 'chase' || m.mode === 'test');
  return { colors: Array.from({ length: n }, (_, i) => (pwr ? pixelColor(m, i, n) : null)), bright, pwr };
}
