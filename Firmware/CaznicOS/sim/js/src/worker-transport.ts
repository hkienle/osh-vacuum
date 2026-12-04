/**
 * The simulator as a transport in the browser and the desktop webview (PLAN §7.9): each connection starts a Web
 * Worker that boots the WebAssembly core; closing it shuts the core down, saves storage and ends the worker. The
 * simulated device keeps its configurations in IndexedDB, so they survive a reload like a real device's flash.
 */
import type { ByteTransport, FromWorker, SimProvider, ToWorker } from './types';

/** How long a closing worker gets to save storage before it is terminated. */
const CLOSE_GRACE_MS = 1500;

export class WorkerSimTransport implements ByteTransport {
  readonly info = { kind: 'sim', label: 'Simulator' } as const;
  private worker: Worker | null = null;
  private dataCb: ((bytes: Uint8Array) => void) | null = null;
  private closeCb: ((reason?: string) => void) | null = null;
  private ended = false;
  private onClosed: (() => void) | null = null;

  constructor(private readonly options: { persist: boolean } = { persist: true }) {}

  open(): Promise<void> {
    const worker = new Worker(new URL('./worker.ts', import.meta.url), { type: 'module', name: 'caznic-sim' });
    this.worker = worker;
    return new Promise((resolve, reject) => {
      let opened = false;
      worker.onmessage = (event: MessageEvent<FromWorker>) => {
        const message = event.data;
        switch (message.type) {
          case 'ready':
            opened = true;
            resolve();
            break;
          case 'tx':
            this.dataCb?.(message.bytes);
            break;
          case 'failed':
            if (opened) this.end(message.message);
            else this.fail(message.message, reject);
            break;
          case 'closed':
            this.onClosed?.();
            break;
        }
      };
      worker.onerror = (event) => {
        event.preventDefault();
        const reason = `The simulator stopped: ${event.message || 'the worker failed to load'}`;
        if (opened) this.end(reason);
        else this.fail(reason, reject);
      };
      this.send({ type: 'open', persist: this.options.persist });
    });
  }

  async write(bytes: Uint8Array): Promise<void> {
    if (this.ended || !this.worker) throw new Error('The simulator is not running');
    this.send({ type: 'rx', bytes });
  }

  async close(): Promise<void> {
    if (this.ended || !this.worker) return;
    const closed = new Promise<void>((resolve) => {
      this.onClosed = resolve;
      setTimeout(resolve, CLOSE_GRACE_MS);
    });
    this.send({ type: 'close' });
    await closed;
    this.end('closed');
  }

  onData(cb: (bytes: Uint8Array) => void): void {
    this.dataCb = cb;
  }

  onClose(cb: (reason?: string) => void): void {
    this.closeCb = cb;
  }

  private send(message: ToWorker): void {
    this.worker?.postMessage(message);
  }

  private fail(reason: string, reject: (error: Error) => void): void {
    this.terminate();
    this.ended = true;
    reject(new Error(reason));
  }

  /** Ends the transport once and reports why. */
  private end(reason: string): void {
    if (this.ended) return;
    this.ended = true;
    this.terminate();
    this.closeCb?.(reason);
  }

  private terminate(): void {
    this.worker?.terminate();
    this.worker = null;
  }
}

/** The "Try without a device" provider for both shells. */
export function simProvider(options: { persist?: boolean } = {}): SimProvider {
  return {
    id: 'sim',
    availability: () =>
      typeof Worker === 'undefined' || typeof WebAssembly === 'undefined'
        ? { ok: false, reason: 'Needs WebAssembly and Web Workers' }
        : { ok: true },
    pick: async () => new WorkerSimTransport({ persist: options.persist ?? true }),
  };
}
