/**
 * The WebAssembly core through its transport (PLAN M6): the same firmware code as the device, answering the real
 * line protocol on a virtual clock.
 */
import { afterEach, beforeEach, describe, expect, it } from 'vitest';
import { openSim, type InProcessSimTransport } from './node';

/** A minimal line-protocol client for these tests; the app's real client is tested against the sim in @caznic/app. */
class LineClient {
  readonly frames: Record<string, unknown>[] = [];
  private nextReq = 1;
  private partial = '';

  constructor(readonly sim: InProcessSimTransport) {
    const decoder = new TextDecoder();
    sim.onData((bytes) => {
      const lines = (this.partial + decoder.decode(bytes)).split('\n');
      this.partial = lines.pop()!;
      for (const line of lines) if (line.trim()) this.frames.push(JSON.parse(line) as Record<string, unknown>);
    });
  }

  /** Sends a request and returns its `r`, or throws the device's error code. */
  async request(cmd: string, args: Record<string, unknown> = {}): Promise<Record<string, unknown>> {
    const req = this.nextReq++;
    await this.sim.write(new TextEncoder().encode(`${JSON.stringify({ req, cmd, ...args })}\n`));
    for (let waited = 0; waited < 1000; waited += 5) {
      await Promise.resolve();
      const answer = this.frames.find((f) => f.req === req);
      if (answer) {
        if (answer.ok !== true) throw new Error(String((answer.err as { code?: string } | undefined)?.code ?? JSON.stringify(answer)));
        return (answer.r ?? {}) as Record<string, unknown>;
      }
      this.sim.advance(5);
    }
    throw new Error(`no answer to ${cmd}`);
  }

  /** Runs virtual time and lets the delivered bytes arrive. */
  async run(ms: number): Promise<void> {
    this.sim.advance(ms);
    await Promise.resolve();
  }

  /** Holds a virtual button for `ms`, refreshing it like the app does (the device lets go after 1 s on its own). */
  async hold(btn: string, ms: number): Promise<void> {
    for (let held = 0; held < ms; held += 500) {
      await this.request('input.button', { btn, down: true });
      await this.run(Math.min(500, ms - held));
    }
    await this.request('input.button', { btn, down: false });
  }

  /** Stages a document on the device and returns its transfer handle. */
  async upload(text: string): Promise<unknown> {
    const bytes = new TextEncoder().encode(text);
    const put = await this.request('xfer.put', { size: bytes.length, crc: crc32Hex(bytes) });
    for (let offset = 0; offset < bytes.length; offset += Number(put.chunk)) {
      const chunk = bytes.subarray(offset, offset + Number(put.chunk));
      await this.request('xfer.data', { x: put.x, o: offset, d: Buffer.from(chunk).toString('base64') });
    }
    return put.x;
  }

  /** Reads a document the device staged (the answer of graph.get, cfg.read …). */
  async download(handle: Record<string, unknown>): Promise<string> {
    const parts: Buffer[] = [];
    for (let offset = 0, done = false; !done; ) {
      const chunk = await this.request('xfer.read', { x: handle.x, o: offset });
      parts.push(Buffer.from(String(chunk.d), 'base64'));
      offset = Number(chunk.o);
      done = Boolean(chunk.done);
    }
    return Buffer.concat(parts).toString('utf8');
  }

  latest(t: string): Record<string, unknown> | undefined {
    return this.frames.filter((f) => f.t === t).at(-1);
  }
}

let sim: InProcessSimTransport;
let client: LineClient;

beforeEach(async () => {
  sim = await openSim();
  client = new LineClient(sim);
});

afterEach(async () => {
  await sim.close();
});

/** Reads one output port of the running graph ("node.port"). */
async function read(port: string): Promise<unknown> {
  const r = await client.request('live.read', { ports: [port] });
  return (r.v as Record<string, unknown> | undefined)?.[port];
}

describe('WebAssembly simulator', () => {
  it('answers hello as a simulated Main PCB V2', async () => {
    const hello = await client.request('hello', { client: 'sim-test 1', control: true });
    expect(hello).toMatchObject({ proto: 1, board: 'main-pcb-v2', control: true });
    expect(hello.caps).toContain('sim');
  });

  it('boots the default configuration', async () => {
    await client.request('hello', { client: 'sim-test 1', control: true });
    const doc = JSON.parse(await client.download(await client.request('graph.get'))) as { nodes: { type: string }[] };
    expect(doc.nodes.map((n) => n.type)).toEqual(expect.arrayContaining(['button', 'levels', 'motor', 'led_strip']));
  });

  it('runs the motor while TRIG is held and stops it after release', async () => {
    await client.request('hello', { client: 'sim-test 1', control: true });
    const held = client.hold('trig', 3000);
    await client.run(0);
    await held;
    await client.run(2000);
    expect(client.frames.filter((f) => f.k === 'motor').map((f) => f.state)).toEqual(expect.arrayContaining(['starting', 'running', 'stopping']));
    expect(await read('motor.running')).toBe(false);
    expect(Number(await read('motor.level'))).toBe(0);
  });

  it('steps the speed with PLUS and shows it on the LED strip', async () => {
    await client.request('hello', { client: 'sim-test 1', control: true });
    await client.request('sub.set', { ports: '*', hz: 10, sys_hz: 2, leds: true });
    const before = Number(await read('speed.value'));
    await client.hold('plus', 100);
    await client.run(300);
    expect(Number(await read('speed.value'))).toBeGreaterThan(before);
    expect(client.latest('led')).toBeDefined();
    expect(client.latest('val')).toBeDefined();
    expect(client.latest('sys')).toBeDefined();
  });

  it('loads an edited graph as a live preview', async () => {
    await client.request('hello', { client: 'sim-test 1', control: true });
    const text = await client.download(await client.request('graph.get'));
    const doc = JSON.parse(text) as { nodes: { id: string; params?: Record<string, unknown> }[] };
    const speed = doc.nodes.find((n) => n.id === 'speed')!;
    speed.params = { ...speed.params, levels: [20, 40] };
    const loaded = await client.request('graph.load', { x: await client.upload(JSON.stringify(doc)) });
    expect(loaded.problems ?? []).toEqual([]);
    await client.run(50);
    // A hot swap keeps the node's state (still the first level), so the edited value shows at once.
    expect(Number(await read('speed.value'))).toBe(20);
    expect((await client.request('graph.get')).preview).toBe(true);
  });

  it('keeps time paused while sim.time is 0', async () => {
    await client.request('hello', { client: 'sim-test 1', control: true });
    await client.request('sim.time', { speed: 0 });
    const state = await client.request('sim.get');
    expect(state.speed).toBe(0);
  });
});

/** CRC-32 (IEEE) as 8 hex digits, as the transfer commands expect. */
function crc32Hex(bytes: Uint8Array): string {
  let crc = ~0;
  for (const byte of bytes) {
    crc ^= byte;
    for (let k = 0; k < 8; k++) crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1));
  }
  return (~crc >>> 0).toString(16).padStart(8, '0');
}
