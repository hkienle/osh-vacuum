/**
 * The transport shapes the app expects (`Transport` and `TransportProvider` in @caznic/app's platform.ts), restated
 * here so this package depends on nothing; TypeScript checks the match where a shell passes them to the app.
 */
export interface ByteTransport {
  readonly info: { kind: 'sim'; label: string };
  open(): Promise<void>;
  close(): Promise<void>;
  write(bytes: Uint8Array): Promise<void>;
  onData(cb: (bytes: Uint8Array) => void): void;
  onClose(cb: (reason?: string) => void): void;
}

export interface SimProvider {
  readonly id: 'sim';
  availability(): { ok: boolean; reason?: string };
  pick(): Promise<ByteTransport | null>;
}

/** Messages between the page and the simulator worker. */
export type ToWorker = { type: 'open'; persist: boolean } | { type: 'rx'; bytes: Uint8Array } | { type: 'close' };

export type FromWorker =
  | { type: 'ready' }
  | { type: 'tx'; bytes: Uint8Array }
  | { type: 'failed'; message: string }
  | { type: 'closed' };
