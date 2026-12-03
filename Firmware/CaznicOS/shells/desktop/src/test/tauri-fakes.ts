/**
 * Stand-ins for @tauri-apps/api: `invoke` answers from a per-test table and records every call; `Channel` keeps its
 * `onmessage` so a test can play the Rust side; `listen` keeps handlers so a test can emit events.
 */
import { vi } from 'vitest';

export class FakeChannel<T = unknown> {
  onmessage: (message: T) => void = () => undefined;
}

type Handler = (args: unknown) => unknown;

export const tauri = {
  handlers: new Map<string, Handler>(),
  listeners: new Map<string, (event: { payload: unknown }) => void>(),
  invoke: vi.fn(async (command: string, args?: unknown) => {
    const handler = tauri.handlers.get(command);
    if (!handler) throw `no handler for ${command}`;
    return handler(args);
  }),
  /** Plays the Rust side emitting an event. */
  emit(event: string, payload: unknown) {
    tauri.listeners.get(event)?.({ payload });
  },
  reset() {
    tauri.handlers.clear();
    tauri.listeners.clear();
    tauri.invoke.mockClear();
  },
  /** The arguments of the last call of `command`. */
  argsOf<T = Record<string, unknown>>(command: string): T {
    const calls = tauri.invoke.mock.calls.filter(([name]) => name === command);
    return calls.at(-1)?.[1] as T;
  },
};

export const coreModule = () => ({ invoke: tauri.invoke, Channel: FakeChannel });
export const eventModule = () => ({
  listen: vi.fn(async (event: string, handler: (event: { payload: unknown }) => void) => {
    tauri.listeners.set(event, handler);
    return () => tauri.listeners.delete(event);
  }),
});
