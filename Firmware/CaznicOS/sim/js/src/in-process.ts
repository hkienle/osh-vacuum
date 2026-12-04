/**
 * The simulator in the calling thread, for tests and scripts (PLAN §7.9, §10.2).
 *
 * Manual time (default): virtual time moves only through `advance()`, plus a short burst after every write so a
 * request gets its answer without the caller stepping. Real time (`realTime`): a timer drives the device like the
 * worker does, so code with its own timers (the app's session, preview debouncing) meets a device that lives on.
 * Output is always delivered asynchronously, like bytes from a real stream.
 */
import { SimCore } from './core';
import { SlotClock } from './clock';
import { TxBuffer } from './tx-buffer';
import type { ByteTransport } from './types';

/** Virtual time run after each write in manual mode: enough for the link step to read the line and answer it. */
const ANSWER_MS = 20;
/** Timer period and catch-up limit in real-time mode, as in the worker. */
const TICK_MS = 10;
const MAX_CATCH_UP = 40;

export interface InProcessOptions {
  /** The .wasm file's bytes (Node cannot fetch it next to the module). */
  wasmBinary?: ArrayBuffer;
  /** Let a timer advance time in real time instead of `advance()`. */
  realTime?: boolean;
}

export class InProcessSimTransport implements ByteTransport {
  readonly info = { kind: 'sim', label: 'Simulator (in-process)' } as const;
  private core: SimCore | null = null;
  private timer: ReturnType<typeof setInterval> | undefined;
  private readonly output = new TxBuffer();
  private dataCb: ((bytes: Uint8Array) => void) | null = null;
  private closeCb: ((reason?: string) => void) | null = null;

  constructor(private readonly options: InProcessOptions = {}) {}

  async open(): Promise<void> {
    const core = await SimCore.load({
      ...(this.options.wasmBinary ? { wasmBinary: this.options.wasmBinary } : {}),
      onTx: (bytes) => this.output.push(bytes),
    });
    this.core = core;
    if (this.options.realTime) {
      const clock = new SlotClock(core.slotMs, MAX_CATCH_UP, performance.now());
      this.timer = setInterval(() => {
        const slots = clock.take(performance.now(), core.speed);
        if (slots > 0) core.step(slots * core.slotMs);
        this.deliver();
      }, TICK_MS);
    }
    this.deliver();
  }

  async write(bytes: Uint8Array): Promise<void> {
    if (!this.core) throw new Error('The simulator is not running');
    this.core.receive(bytes);
    if (!this.options.realTime) {
      this.core.step(ANSWER_MS);
      this.deliver();
    }
  }

  /** Advances virtual time by `ms` and delivers what the device sent meanwhile (also allowed in real-time mode). */
  advance(ms: number): void {
    if (!this.core) throw new Error('The simulator is not running');
    this.core.step(ms);
    this.deliver();
  }

  async close(): Promise<void> {
    if (!this.core) return;
    clearInterval(this.timer);
    this.core.stop();
    this.core = null;
    this.closeCb?.('closed');
  }

  onData(cb: (bytes: Uint8Array) => void): void {
    this.dataCb = cb;
  }

  onClose(cb: (reason?: string) => void): void {
    this.closeCb = cb;
  }

  private deliver(): void {
    const bytes = this.output.take();
    if (bytes) queueMicrotask(() => this.dataCb?.(bytes));
  }
}
