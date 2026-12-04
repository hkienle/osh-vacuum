/**
 * An in-memory device for unit tests: a Transport that parses request lines, implements the transfer commands
 * (`xfer.*`) and forwards everything else to a handler. Tests stage documents with `stage()` and read uploads back.
 *
 * Code modules (M23 contract §2.8): a `drv.check`, `drv.test` or `drv.install` with a `wasm` handle consumes that
 * module, which then sits in a one-entry RAM cache (and, once installed, in `packages`). An `xfer.put` naming the
 * SHA-256, size and CRC of a module the device holds answers `have` with a complete slot, as the firmware does. The
 * fake trusts the SHA-256 the upload named (it hashes nothing itself); size and CRC are checked.
 */
import type { Transport } from '../platform';
import { LineDecoder, encodeLine } from '../protocol/framing';
import { crc32Hex, fromBase64, toBase64, utf8 } from '../protocol/codec';

export type Handler = (cmd: string, args: Record<string, unknown>, device: FakeDevice) => unknown;

/** Returned by an override to leave a request unanswered (the answer got lost on the way). */
export const NO_REPLY = Symbol('no reply');

export type Override = (args: Record<string, unknown>, builtIn: () => unknown) => unknown;

export class DeviceErrorReply extends Error {
  constructor(
    readonly code: string,
    message: string,
  ) {
    super(message);
  }
}

export class FakeDevice implements Transport {
  readonly info: Transport['info'] = { kind: 'usb', label: 'fake' };
  readonly requests: { cmd: string; args: Record<string, unknown> }[] = [];
  private receiver: ((bytes: Uint8Array) => void) | null = null;
  private closer: ((reason?: string) => void) | null = null;
  private readonly decoder = new LineDecoder((message) => this.handle(message as Record<string, unknown>));
  private readonly buffers = new Map<number, Uint8Array>();
  /** The SHA-256 an upload named in its `xfer.put`, by slot. */
  private readonly claimed = new Map<number, string>();
  private nextBuffer = 1;
  /** The module the last drv.* command consumed (the firmware's one-entry RAM cache). */
  ramCache: Module | null = null;
  /** Installed code packages by id. */
  readonly packages = new Map<string, { manifest: string } & Module>();
  /** Requests are answered only while true (set false to test timeouts). */
  answering = true;
  /** Replaces the answer to a command, e.g. to play a misbehaving device. `builtIn` gives the normal answer. */
  readonly overrides = new Map<string, Override>();

  constructor(private readonly handler: Handler) {}

  async open(): Promise<void> {}

  async close(): Promise<void> {
    this.closer?.('closed');
  }

  async write(bytes: Uint8Array): Promise<void> {
    this.decoder.push(bytes);
  }

  onData(cb: (bytes: Uint8Array) => void): void {
    this.receiver = cb;
  }

  onClose(cb: (reason?: string) => void): void {
    this.closer = cb;
  }

  /** Sends an unsolicited frame to the app. */
  emit(frame: Record<string, unknown>): void {
    queueMicrotask(() => this.receiver?.(encodeLine(frame)));
  }

  /** Stages `text` for download and returns the handle fields a command answers with. */
  stage(text: string): { x: number; size: number; crc: string } {
    const bytes = utf8.encode(text);
    const x = this.nextBuffer++;
    this.buffers.set(x, bytes);
    return { x, size: bytes.length, crc: crc32Hex(bytes) };
  }

  /** Text of an uploaded buffer. */
  uploaded(x: unknown): string {
    return utf8.decode(this.uploadedBytes(x));
  }

  /** Bytes of an uploaded buffer (a module). */
  uploadedBytes(x: unknown): Uint8Array {
    return this.buffers.get(Number(x)) ?? new Uint8Array();
  }

  /** Simulates the link dropping. */
  drop(reason = 'unplugged'): void {
    this.closer?.(reason);
  }

  // -------------------------------------------------------------------------------------------------------------------

  private handle(message: Record<string, unknown>): void {
    const { req, cmd, ...args } = message as { req: number; cmd: string } & Record<string, unknown>;
    this.requests.push({ cmd, args });
    if (!this.answering) return;
    let reply: Record<string, unknown>;
    try {
      const result = this.dispatch(cmd, args);
      if (result === NO_REPLY) return;
      reply = { req, ok: true, r: result ?? {} };
    } catch (error) {
      const code = error instanceof DeviceErrorReply ? error.code : 'internal';
      reply = { req, ok: false, err: { code, msg: (error as Error).message } };
    }
    queueMicrotask(() => this.receiver?.(encodeLine(reply)));
  }

  private dispatch(cmd: string, args: Record<string, unknown>): unknown {
    const override = this.overrides.get(cmd);
    return override ? override(args, () => this.builtIn(cmd, args)) : this.builtIn(cmd, args);
  }

  private builtIn(cmd: string, args: Record<string, unknown>): unknown {
    switch (cmd) {
      case 'ping':
        return { ms: 0 };
      case 'xfer.put': {
        const x = this.nextBuffer++;
        const sha256 = typeof args.sha256 === 'string' ? args.sha256 : undefined;
        const held = sha256 ? this.heldModule(sha256, Number(args.size), String(args.crc)) : undefined;
        this.buffers.set(x, held ? held.bytes.slice() : new Uint8Array(0));
        if (sha256) this.claimed.set(x, sha256);
        return held ? { x, chunk: 64, have: true } : { x, chunk: 64 };
      }
      case 'xfer.data': {
        const x = Number(args.x);
        const previous = this.buffers.get(x) ?? new Uint8Array(0);
        if (Number(args.o) !== previous.length) throw new DeviceErrorReply('bad_args', 'offset');
        const chunk = fromBase64(String(args.d));
        const next = new Uint8Array(previous.length + chunk.length);
        next.set(previous);
        next.set(chunk, previous.length);
        this.buffers.set(x, next);
        return { o: next.length };
      }
      case 'xfer.read': {
        const bytes = this.buffers.get(Number(args.x)) ?? new Uint8Array(0);
        const o = Number(args.o);
        const chunk = bytes.subarray(o, o + 64);
        return { d: toBase64(chunk), o: o + chunk.length, done: o + chunk.length >= bytes.length };
      }
      case 'drv.check':
      case 'drv.test':
      case 'drv.install':
        if (args.wasm !== undefined) return this.consumePackage(cmd, args);
        return this.handler(cmd, args, this);
      default:
        return this.handler(cmd, args, this);
    }
  }

  /** A module the device holds with this SHA-256, size and CRC: the RAM cache or an installed package. */
  private heldModule(sha256: string, size: number, crc: string): Module | undefined {
    const candidates = [this.ramCache, ...this.packages.values()];
    return candidates.find((m): m is Module => Boolean(m && m.sha256 === sha256 && m.bytes.length === size && crc32Hex(m.bytes) === crc.toLowerCase()));
  }

  /** drv.* with a module: the handler answers; the module goes into the RAM cache, and on install into `packages`. */
  private consumePackage(cmd: string, args: Record<string, unknown>): unknown {
    const x = Number(args.wasm);
    const bytes = this.buffers.get(x);
    if (!bytes) throw new DeviceErrorReply('not_found', 'wasm');
    const module: Module = { bytes, sha256: this.claimed.get(x) ?? '' };
    const result = this.handler(cmd, args, this);
    if (module.sha256) this.ramCache = module;
    if (cmd === 'drv.install') {
      const manifest = this.uploaded(args.x);
      const id = String((JSON.parse(manifest) as { id?: unknown }).id);
      this.packages.set(id, { manifest, ...module });
    }
    return result;
  }
}

/** A code module the fake device holds. */
export interface Module {
  bytes: Uint8Array;
  sha256: string;
}
