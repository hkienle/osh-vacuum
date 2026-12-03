/**
 * Things the device only keeps while the app keeps asking: held virtual buttons and port overrides (PLAN §6.3).
 *
 * The firmware releases a virtual button after 1 s and drops an override after its TTL (≤ 5 s) unless refreshed, so a
 * lost link can never leave a button pressed or a value forced. This module does the refreshing for the app.
 */
import { getSession } from './session';
import type { PortValue } from '../protocol/messages';

const BUTTON_REFRESH_MS = 400;
/** A virtual button lets go on its own after this long, whatever happens in the UI. */
const BUTTON_HOLD_MAX_MS = 60_000;
const OVERRIDE_TTL_MS = 3000;
const OVERRIDE_REFRESH_MS = 2000;

interface Hold {
  timer: ReturnType<typeof setInterval>;
}

interface ButtonHold extends Hold {
  limit: ReturnType<typeof setTimeout>;
  /** Resolves when the hold ends for any reason (release, STOP, disconnect, time limit). */
  ended: Promise<void>;
  end: () => void;
}

const buttons = new Map<string, ButtonHold>();
const overrides = new Map<string, Hold & { until: number; value: PortValue }>();

function send(cmd: string, args: Record<string, unknown>): Promise<unknown> {
  const session = getSession();
  return session ? session.client.request(cmd, args) : Promise.resolve(undefined);
}

// ---------------------------------------------------------------------------------------------------------------------
// Virtual buttons

/** Presses a virtual button until `releaseButton`, STOP, the link drops or one minute has passed. */
export async function holdButton(btn: string): Promise<void> {
  if (buttons.has(btn)) return;
  let end!: () => void;
  const ended = new Promise<void>((resolve) => (end = resolve));
  buttons.set(btn, {
    timer: setInterval(() => void send('input.button', { btn, down: true }).catch(() => releaseButton(btn)), BUTTON_REFRESH_MS),
    limit: setTimeout(() => void releaseButton(btn), BUTTON_HOLD_MAX_MS),
    ended,
    end,
  });
  await send('input.button', { btn, down: true });
}

/** Stops refreshing a held button; true if it was held. */
function forgetButton(btn: string): boolean {
  const hold = buttons.get(btn);
  if (!hold) return false;
  clearInterval(hold.timer);
  clearTimeout(hold.limit);
  buttons.delete(btn);
  hold.end();
  return true;
}

export async function releaseButton(btn: string): Promise<void> {
  if (!forgetButton(btn)) return;
  await send('input.button', { btn, down: false }).catch(() => undefined);
}

/** Presses a button for `durationMs`, then releases it. Returns early when the hold ends otherwise (STOP). */
export async function pressButton(btn: string, durationMs: number): Promise<void> {
  await holdButton(btn);
  const hold = buttons.get(btn);
  if (!hold) return;
  let timer: ReturnType<typeof setTimeout> | undefined;
  await Promise.race([hold.ended, new Promise<void>((resolve) => (timer = setTimeout(resolve, durationMs)))]);
  clearTimeout(timer);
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

/** STOP: lets go of every held button and forced port now, instead of waiting for the device-side timeouts. */
export async function releaseAllHolds(): Promise<void> {
  const held = [...buttons.keys()].filter(forgetButton);
  const forced = overrides.size > 0;
  for (const port of [...overrides.keys()]) clearOverrideTimer(port);
  const releases = held.map((btn) => send('input.button', { btn, down: false }));
  if (forced) releases.push(send('override.clear', {}));
  await Promise.allSettled(releases);
}

/** Stops all refreshing (on disconnect). The device lets everything lapse on its own. */
export function dropAllHolds(): void {
  for (const btn of [...buttons.keys()]) forgetButton(btn);
  for (const port of [...overrides.keys()]) clearOverrideTimer(port);
}
