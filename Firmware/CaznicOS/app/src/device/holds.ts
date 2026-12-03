/**
 * Things the device only keeps while the app keeps asking: held virtual buttons and port overrides (PLAN §6.3).
 *
 * The firmware releases a virtual button after 1 s and drops an override after its TTL (≤ 5 s) unless refreshed, so a
 * lost link can never leave a button pressed or a value forced. This module does the refreshing for the app.
 */
import { getSession } from './session';
import type { PortValue } from '../protocol/messages';

const BUTTON_REFRESH_MS = 400;
const OVERRIDE_TTL_MS = 3000;
const OVERRIDE_REFRESH_MS = 2000;

interface Hold {
  timer: ReturnType<typeof setInterval>;
}

const buttons = new Map<string, Hold>();
const overrides = new Map<string, Hold & { until: number; value: PortValue }>();

function send(cmd: string, args: Record<string, unknown>): Promise<unknown> {
  const session = getSession();
  return session ? session.client.request(cmd, args) : Promise.resolve(undefined);
}

// ---------------------------------------------------------------------------------------------------------------------
// Virtual buttons

/** Presses a virtual button until `releaseButton` (or the link drops). */
export async function holdButton(btn: string): Promise<void> {
  if (buttons.has(btn)) return;
  const timer = setInterval(() => void send('input.button', { btn, down: true }).catch(() => releaseButton(btn)), BUTTON_REFRESH_MS);
  buttons.set(btn, { timer });
  await send('input.button', { btn, down: true });
}

export async function releaseButton(btn: string): Promise<void> {
  const hold = buttons.get(btn);
  if (!hold) return;
  clearInterval(hold.timer);
  buttons.delete(btn);
  await send('input.button', { btn, down: false }).catch(() => undefined);
}

/** Presses a button for `durationMs`, then releases it. */
export async function pressButton(btn: string, durationMs: number): Promise<void> {
  await holdButton(btn);
  await new Promise((resolve) => setTimeout(resolve, durationMs));
  await releaseButton(btn);
}

// ---------------------------------------------------------------------------------------------------------------------
// Overrides

/** Forces a port to `value` for `durationMs` (refreshing the device-side TTL meanwhile). */
export async function overridePort(port: string, value: PortValue, durationMs: number): Promise<void> {
  clearOverrideTimer(port);
  const until = Date.now() + durationMs;
  const refresh = () => {
    const left = until - Date.now();
    if (left <= 0) {
      clearOverrideTimer(port);
      return;
    }
    void send('override.set', { port, value, ttl_ms: Math.min(OVERRIDE_TTL_MS, left) }).catch(() => clearOverrideTimer(port));
  };
  overrides.set(port, { timer: setInterval(refresh, OVERRIDE_REFRESH_MS), until, value });
  await send('override.set', { port, value, ttl_ms: Math.min(OVERRIDE_TTL_MS, durationMs) });
}

/** Clears one override, or all when `port` is omitted. */
export async function clearOverrides(port?: string): Promise<void> {
  if (port) clearOverrideTimer(port);
  else for (const key of [...overrides.keys()]) clearOverrideTimer(key);
  await send('override.clear', port ? { port } : {});
}

export function activeOverrides(): Record<string, PortValue> {
  return Object.fromEntries([...overrides.entries()].map(([port, o]) => [port, o.value]));
}

function clearOverrideTimer(port: string): void {
  const hold = overrides.get(port);
  if (hold) clearInterval(hold.timer);
  overrides.delete(port);
}

/** Stops all refreshing (on disconnect). The device lets everything lapse on its own. */
export function dropAllHolds(): void {
  for (const hold of buttons.values()) clearInterval(hold.timer);
  for (const hold of overrides.values()) clearInterval(hold.timer);
  buttons.clear();
  overrides.clear();
}
