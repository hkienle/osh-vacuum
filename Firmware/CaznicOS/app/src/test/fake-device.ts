/**
 * An in-memory device for unit tests: a Transport that parses request lines, implements the transfer commands
 * (`xfer.*`) and forwards everything else to a handler. Tests stage documents with `stage()` and read uploads back.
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
  private nextBuffer = 1;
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
    return utf8.decode(this.buffers.get(Number(x)) ?? new Uint8Array());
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
        this.buffers.set(x, new Uint8Array(0));
        return { x, chunk: 64 };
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
      default:
        return this.handler(cmd, args, this);
    }
  }
}
