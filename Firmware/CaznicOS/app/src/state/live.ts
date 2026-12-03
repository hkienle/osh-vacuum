/**
 * High-rate live data, kept outside React state (PLAN §7.4).
 *
 * Telemetry arrives up to 50 times per second. Putting it into the store would re-render the whole app; instead this
 * module keeps the latest value and a 60-second history per port and notifies subscribers at most once per animation
 * frame. Components read it with `useLiveValue` / `useLiveHistory`.
 */
import { useSyncExternalStore } from 'react';
import type { DispFrame, PortValue, ValFrame } from '../protocol/messages';

const HISTORY_SECONDS = 60;
const HISTORY_CAPACITY = HISTORY_SECONDS * 50;

/** Fixed-size ring of (time, number) samples. Booleans are stored as 0/1, invalid as NaN. */
class Ring {
  readonly t = new Float64Array(HISTORY_CAPACITY);
  readonly v = new Float64Array(HISTORY_CAPACITY);
  private head = 0;
  private count = 0;

  push(time: number, value: number): void {
    this.t[this.head] = time;
    this.v[this.head] = value;
    this.head = (this.head + 1) % HISTORY_CAPACITY;
    this.count = Math.min(this.count + 1, HISTORY_CAPACITY);
  }

  /** Samples newer than `since`, oldest first. */
  slice(since: number): { t: number[]; v: number[] } {
    const t: number[] = [];
    const v: number[] = [];
    for (let i = 0; i < this.count; i++) {
      const at = (this.head - this.count + i + HISTORY_CAPACITY) % HISTORY_CAPACITY;
      if (this.t[at]! >= since) {
        t.push(this.t[at]!);
        v.push(this.v[at]!);
      }
    }
    return { t, v };
  }
}

type Listener = () => void;

export class LiveData {
  private map: string[] = [];
  private generation = -1;
  private readonly latest = new Map<string, PortValue>();
  private readonly rings = new Map<string, Ring>();
  private readonly listeners = new Map<string, Set<Listener>>();
  private readonly dirty = new Set<string>();
  private frameScheduled = false;
  private pixels: string[] = [];
  private readonly displays = new Map<string, DispFrame>();

  /**
   * Sets the port map of a telemetry subscription (from `sub.set` or a `sub.map` event). Values and history of ports
   * that are gone are dropped; app-side keys ("@btn:…", "@vbtn:…") are not ports and stay.
   */
  setMap(generation: number, map: string[]): void {
    this.generation = generation;
    this.map = map;
    const keep = new Set(map);
    const gone = (key: string) => !key.startsWith('@') && !keep.has(key);
    for (const key of [...this.latest.keys()]) if (gone(key)) this.latest.delete(key);
    for (const key of [...this.rings.keys()]) if (gone(key)) this.rings.delete(key);
    this.markAll();
  }

  /** Applies a `val` frame. Frames of an older graph generation are ignored. */
  applyFrame(frame: ValFrame, now = performance.now()): void {
    if (frame.g !== this.generation) return;
    const offset = frame.o ?? 0;
    frame.v.forEach((value, i) => {
      const key = this.map[offset + i];
      if (key !== undefined) this.set(key, value, now);
    });
  }

  /** Sets one value directly (snapshots from `live.read`, overrides shown before the device confirms). */
  set(key: string, value: PortValue, now = performance.now()): void {
    this.latest.set(key, value);
    const numeric = typeof value === 'number' ? value : typeof value === 'boolean' ? Number(value) : NaN;
    if (typeof value !== 'string') this.ring(key).push(now, numeric);
    this.mark(key);
  }

  /** LED strip mirror: "RRGGBBRRGGBB…" → ["#RRGGBB", …]. */
  setPixels(hex: string): void {
    const out: string[] = [];
    for (let i = 0; i + 6 <= hex.length; i += 6) out.push('#' + hex.slice(i, i + 6));
    this.pixels = out;
    this.mark('@leds');
  }

  setDisplay(frame: DispFrame): void {
    this.displays.set(frame.node, frame);
    this.mark(`@disp:${frame.node}`);
  }

  get(key: string): PortValue | undefined {
    return this.latest.get(key);
  }

  getPixels(): string[] {
    return this.pixels;
  }

  getDisplay(node: string): DispFrame | undefined {
    return this.displays.get(node);
  }

  /** Numeric history of a port for the last `seconds`. */
  history(key: string, seconds: number, now = performance.now()): { t: number[]; v: number[] } {
    return this.rings.get(key)?.slice(now - seconds * 1000) ?? { t: [], v: [] };
  }

  /** All latest values (for MCP `live.read` and debugging). */
  snapshot(keys?: readonly string[]): Record<string, PortValue> {
    const out: Record<string, PortValue> = {};
    for (const key of keys ?? this.map) out[key] = this.latest.get(key) ?? null;
    return out;
  }

  get keys(): readonly string[] {
    return this.map;
  }

  subscribe(key: string, listener: Listener): () => void {
    let set = this.listeners.get(key);
    if (!set) {
      set = new Set();
      this.listeners.set(key, set);
    }
    set.add(listener);
    return () => set.delete(listener);
  }

  clear(): void {
    this.map = [];
    this.generation = -1;
    this.latest.clear();
    this.rings.clear();
    this.pixels = [];
    this.displays.clear();
    this.markAll();
  }

  // -------------------------------------------------------------------------------------------------------------------

  private ring(key: string): Ring {
    let ring = this.rings.get(key);
    if (!ring) {
      ring = new Ring();
      this.rings.set(key, ring);
    }
    return ring;
  }

  private mark(key: string): void {
    this.dirty.add(key);
    this.scheduleFlush();
  }

  private markAll(): void {
    for (const key of this.listeners.keys()) this.dirty.add(key);
    this.scheduleFlush();
  }

  private scheduleFlush(): void {
    if (this.frameScheduled) return;
    this.frameScheduled = true;
    const run = () => this.flush();
    if (typeof requestAnimationFrame === 'function') requestAnimationFrame(run);
    else setTimeout(run, 16);
  }

  private flush(): void {
    this.frameScheduled = false;
    const keys = [...this.dirty];
    this.dirty.clear();
    for (const key of keys) {
      if (key !== '*') for (const listener of this.listeners.get(key) ?? []) listener();
    }
    // "*" listeners want to know that something changed, once per frame however many keys did.
    if (keys.length > 0) for (const listener of this.listeners.get('*') ?? []) listener();
  }
}

/** The app-wide live data instance. */
export const live = new LiveData();

/** Latest value of a port ("node.port"), re-rendering at most once per frame. */
export function useLiveValue(key: string | null): PortValue | undefined {
  return useSyncExternalStore(
    (cb) => (key ? live.subscribe(key, cb) : () => undefined),
    () => (key ? live.get(key) : undefined),
  );
}

/** The mirrored LED strip pixels. */
export function useLivePixels(): string[] {
  return useSyncExternalStore(
    (cb) => live.subscribe('@leds', cb),
    () => live.getPixels(),
  );
}

/** The mirrored content of a display node. */
export function useLiveDisplay(node: string): DispFrame | undefined {
  return useSyncExternalStore(
    (cb) => live.subscribe(`@disp:${node}`, cb),
    () => live.getDisplay(node),
  );
}
