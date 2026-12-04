import type { Request, Response } from '../proto';
import { isResponse } from '../proto';

/** Something that carries JSON lines: a WebSocket or the in-browser simulator. */
export interface Transport {
  send(line: string): void;
  close(): void;
}

export interface TransportHandlers {
  onOpen(): void;
  onClose(): void;
  onLine(line: string): void;
}

export type TransportFactory = (h: TransportHandlers) => Transport;

export function wsTransport(url: string): TransportFactory {
  return (h) => {
    const ws = new WebSocket(url);
    ws.onopen = () => h.onOpen();
    ws.onclose = () => h.onClose();
    ws.onmessage = (ev) => {
      const text = typeof ev.data === 'string' ? ev.data : '';
      // A frame may carry several lines.
      for (const line of text.split('\n')) if (line.trim()) h.onLine(line);
    };
    return {
      send: (line) => ws.readyState === WebSocket.OPEN && ws.send(line),
      close: () => {
        ws.onclose = null;
        ws.close();
      },
    };
  };
}

export interface ClientEvents {
  state(s: 'connecting' | 'open' | 'closed'): void;
  push(msg: Record<string, unknown>): void;
  request(req: Request): void;
  response(req: Request, res: Response): void;
}

interface Pending { req: Request; resolve(r: Response): void; timer: ReturnType<typeof setTimeout> }

/** Single connection with request/response by id and auto-reconnect. Sends no heartbeat. */
export class Client {
  private t: Transport | null = null;
  private factory: TransportFactory | null = null;
  private nextId = 1;
  private pending = new Map<number, Pending>();
  private retry = 0;
  private retryTimer: ReturnType<typeof setTimeout> | null = null;
  private open = false;

  constructor(private ev: ClientEvents) {}

  use(factory: TransportFactory) {
    this.stop();
    this.factory = factory;
    this.retry = 0;
    this.dial();
  }

  get isOpen() {
    return this.open;
  }

  private dial() {
    if (!this.factory) return;
    this.ev.state('connecting');
    this.t = this.factory({
      onOpen: () => {
        this.open = true;
        this.retry = 0;
        this.ev.state('open');
      },
      onClose: () => {
        this.open = false;
        this.t = null;
        this.failAll('Verbindung zum Backend getrennt');
        this.ev.state('closed');
        const delay = Math.min(5000, 500 * 2 ** this.retry++);
        this.retryTimer = setTimeout(() => this.dial(), delay);
      },
      onLine: (line) => this.onLine(line),
    });
  }

  stop() {
    if (this.retryTimer) clearTimeout(this.retryTimer);
    this.retryTimer = null;
    this.t?.close();
    this.t = null;
    this.open = false;
    this.failAll('Verbindung beendet');
  }

  send<T = unknown>(req: Omit<Request, 'id'>, timeoutMs = 10000): Promise<Response<T>> {
    const id = this.nextId++;
    const full = { ...req, id } as Request;
    return new Promise((resolve) => {
      if (!this.t || !this.open) {
        const res = { id, ok: false, err: 'Backend nicht verbunden' };
        this.ev.request(full);
        this.ev.response(full, res);
        resolve(res as Response<T>);
        return;
      }
      const timer = setTimeout(() => {
        this.pending.delete(id);
        const res = { id, ok: false, err: 'Zeitüberschreitung' };
        this.ev.response(full, res);
        resolve(res as Response<T>);
      }, timeoutMs);
      this.pending.set(id, { req: full, resolve: resolve as (r: Response) => void, timer });
      this.ev.request(full);
      this.t.send(JSON.stringify(full));
    });
  }

  private onLine(line: string) {
    let msg: unknown;
    try {
      msg = JSON.parse(line);
    } catch {
      return;
    }
    if (isResponse(msg)) {
      const p = this.pending.get(msg.id);
      if (!p) return;
      clearTimeout(p.timer);
      this.pending.delete(msg.id);
      this.ev.response(p.req, msg);
      p.resolve(msg);
      return;
    }
    if (msg && typeof msg === 'object') this.ev.push(msg as Record<string, unknown>);
  }

  private failAll(err: string) {
    for (const [id, p] of this.pending) {
      clearTimeout(p.timer);
      const res = { id, ok: false, err };
      this.ev.response(p.req, res);
      p.resolve(res);
    }
    this.pending.clear();
  }
}
