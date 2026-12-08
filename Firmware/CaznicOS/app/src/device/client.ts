/**
 * Request/response client on top of one transport (PLAN §6.1–6.2).
 *
 * Matches responses to requests by number (`req`), limits requests in flight, applies timeouts, keeps the link alive with
 * heartbeats and hands every unsolicited frame (telemetry, events, mirrors) to listeners. It knows nothing about what
 * the commands mean; that is the session's job.
 */
import type { z } from 'zod';
import type { Transport } from '../platform';
import { Emitter } from '../lib/emitter';
import { LineDecoder, encodeLine, type LineStats } from '../protocol/framing';
import { AppError, LINK_TIMEOUT_HINT } from '../protocol/errors';
import { ResponseFrame } from '../protocol/messages';

export interface ClientOptions {
  /** Default timeout per request. */
  timeoutMs?: number;
  /** Heartbeats in a row without any frame from the device before the link counts as lost. */
  maxSilentPings?: number;
  /** A ping is sent when no request went out for this long (device considers the link lost after 3 s). */
  heartbeatMs?: number;
  /** Requests in flight at once (device limit: 4). */
  maxInFlight?: number;
}

export interface RequestOptions<T> {
  timeoutMs?: number;
  /** Parses and types the result `r`. Without a schema the raw value is returned. */
  schema?: z.ZodType<T>;
  /** Safety (STOP): goes out at once, past the queue and the limit of requests in flight. */
  urgent?: boolean;
}

interface Pending {
  id: number;
  cmd: string;
  resolve: (value: unknown) => void;
  reject: (error: AppError) => void;
  timer: ReturnType<typeof setTimeout> | undefined;
  line: Uint8Array;
  timeoutMs: number;
}

export interface ClientStats extends LineStats {
  bytesIn: number;
  bytesOut: number;
  requests: number;
  timeouts: number;
}

type ClientEvents = {
  /** Every unsolicited frame (anything with a "t" field). */
  frame: Record<string, unknown>;
  /** The transport closed; the client is unusable afterwards. */
  close: string | undefined;
};

export class DeviceClient {
  private readonly emitter = new Emitter<ClientEvents>();
  private readonly decoder: LineDecoder;
  private readonly inFlight = new Map<number, Pending>();
  private readonly queue: Pending[] = [];
  private nextId = 1;
  private lastSendAt = 0;
  private silentPings = 0;
  private pinging = false;
  /** Writes go out one after another, so two lines never interleave on any transport. */
  private writing: Promise<void> = Promise.resolve();
  private heartbeat: ReturnType<typeof setInterval> | undefined;
  private closed = false;
  private readonly opts: Required<ClientOptions>;
  private readonly counters = { bytesIn: 0, bytesOut: 0, requests: 0, timeouts: 0 };

  constructor(
    private readonly transport: Transport,
    options: ClientOptions = {},
  ) {
    this.opts = { timeoutMs: 4000, heartbeatMs: 1000, maxInFlight: 4, maxSilentPings: 3, ...options };
    this.decoder = new LineDecoder((message) => this.handleMessage(message));
  }

  /** Attaches to the (already opened) transport and starts the heartbeat. */
  start(): void {
    this.transport.onData((bytes) => {
      this.counters.bytesIn += bytes.length;
      this.decoder.push(bytes);
    });
    this.transport.onClose((reason) => this.shutdown(reason ?? 'closed'));
    this.heartbeat = setInterval(() => this.beat(), Math.max(100, this.opts.heartbeatMs / 2));
  }

  /** Sends a command and resolves with its result, or rejects with an AppError (device code or timeout). */
  request<T = unknown>(cmd: string, args: Record<string, unknown> = {}, opts: RequestOptions<T> = {}): Promise<T> {
    if (this.closed) return Promise.reject(new AppError('disconnected', 'Not connected'));
    const id = this.nextId++;
    // "req" numbers the request; arguments sit beside it, so an argument may itself be called "id".
    let line: Uint8Array;
    try {
      line = encodeLine({ req: id, cmd, ...args });
    } catch (error) {
      return Promise.reject(new AppError('too_large', `"${cmd}" is too long for one message: ${(error as Error).message}`));
    }
    return new Promise<unknown>((resolve, reject) => {
      const pending: Pending = {
        id,
        cmd,
        resolve,
        reject,
        timer: undefined,
        line,
        timeoutMs: opts.timeoutMs ?? this.opts.timeoutMs,
      };
      if (opts.urgent) this.dispatch(pending);
      else {
        this.queue.push(pending);
        this.pump();
      }
    }).then((raw) => (opts.schema ? parseResult(cmd, opts.schema, raw) : (raw as T)));
  }

  on<K extends keyof ClientEvents>(event: K, listener: (payload: ClientEvents[K]) => void): () => void {
    return this.emitter.on(event, listener);
  }

  get stats(): ClientStats {
    return { ...this.decoder.stats, ...this.counters };
  }

  get isClosed(): boolean {
    return this.closed;
  }

  /** Closes the transport; pending requests fail with `disconnected`. */
  async close(): Promise<void> {
    if (this.closed) return;
    await this.transport.close().catch(() => undefined);
    this.shutdown('closed by the app');
  }

  // -------------------------------------------------------------------------------------------------------------------

  private pump(): void {
    while (this.inFlight.size < this.opts.maxInFlight && this.queue.length > 0) this.dispatch(this.queue.shift()!);
  }

  private dispatch(pending: Pending): void {
    this.inFlight.set(pending.id, pending);
    pending.timer = setTimeout(() => this.expire(pending.id), pending.timeoutMs);
    this.send(pending.line);
  }

  private send(line: Uint8Array): void {
    this.lastSendAt = Date.now();
    this.counters.bytesOut += line.length;
    this.counters.requests++;
    this.writing = this.writing
      .then(() => (this.closed ? undefined : this.transport.write(line)))
      .catch((error: unknown) => {
        this.shutdown(error instanceof Error ? error.message : 'write failed');
      });
  }

  /**
   * Pings when nothing went out for a heartbeat, also while requests are still in flight: the device ends a session it
   * has not heard from for 3 s, and answers that are lost or slow must not make the app fall silent. A device that
   * answers no ping while nothing else was waiting is treated as gone; one busy with a slow command (drv.test) is not.
   */
  private beat(): void {
    if (this.closed || this.pinging || Date.now() - this.lastSendAt < this.opts.heartbeatMs) return;
    const busy = this.inFlight.size > 0 || this.queue.length > 0;
    this.pinging = true;
    this.request('ping', {}, { timeoutMs: 3000, urgent: true })
      .catch((error: unknown) => {
        if (busy || !(error instanceof AppError) || error.code !== 'timeout') return;
        if (++this.silentPings >= this.opts.maxSilentPings) {
          // Shut down first, so the reason given is this one and not the transport's "closed".
          this.shutdown('The device stopped answering');
          void this.transport.close().catch(() => undefined);
        }
      })
      .finally(() => (this.pinging = false));
  }

  private expire(id: number): void {
    const pending = this.inFlight.get(id);
    if (!pending) return;
    this.inFlight.delete(id);
    this.counters.timeouts++;
    pending.reject(new AppError('timeout', `No answer to "${pending.cmd}"`, { hint: LINK_TIMEOUT_HINT }));
    this.pump();
  }

  private handleMessage(message: Record<string, unknown>): void {
    this.silentPings = 0;
    if (typeof message.t === 'string') {
      this.emitter.emit('frame', message);
      return;
    }
    if (typeof message.req === 'number') this.settle(message);
  }

  private settle(message: Record<string, unknown>): void {
    const parsed = ResponseFrame.safeParse(message);
    if (!parsed.success) {
      // An answer this app cannot read still ends its request, instead of leaving it to time out.
      const pending = this.inFlight.get(message.req as number);
      if (!pending) return;
      clearTimeout(pending.timer);
      this.inFlight.delete(pending.id);
      pending.reject(new AppError('internal', `Unreadable answer to "${pending.cmd}"`));
      this.pump();
      return;
    }
    const pending = this.inFlight.get(parsed.data.req);
    if (!pending) return;
    clearTimeout(pending.timer);
    this.inFlight.delete(pending.id);
    if (parsed.data.ok) pending.resolve(parsed.data.r ?? {});
    else {
      const err = parsed.data.err ?? { code: 'internal', msg: 'Unknown device error' };
      pending.reject(new AppError(err.code, err.msg, err.details !== undefined ? { details: err.details } : {}));
    }
    this.pump();
  }

  private shutdown(reason: string): void {
    if (this.closed) return;
    this.closed = true;
    clearInterval(this.heartbeat);
    const failed = [...this.inFlight.values(), ...this.queue];
    this.inFlight.clear();
    this.queue.length = 0;
    for (const pending of failed) {
      clearTimeout(pending.timer);
      pending.reject(new AppError('disconnected', 'The connection closed'));
    }
    this.emitter.emit('close', reason);
    this.emitter.clear();
  }
}

function parseResult<T>(cmd: string, schema: z.ZodType<T>, raw: unknown): T {
  const result = schema.safeParse(raw);
  if (result.success) return result.data;
  throw new AppError('internal', `Unexpected answer to "${cmd}": ${result.error.issues[0]?.message ?? 'invalid'}`);
}
