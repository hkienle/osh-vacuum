/**
 * DEV ONLY – a scripted stand-in device for looking at the UI before the WASM simulator exists (M6).
 *
 * It answers the protocol with a small JavaScript model (speed levels, a motor that ramps, an LED bar, two fake Qwiic
 * modules) and streams sys, val and led frames. It is not the CaznicOS core and is never part of a production build:
 * `main.ts` imports it only when `import.meta.env.DEV` is set. Remove it once @caznic/sim provides the simulator.
 */
import type { TransportProvider } from '@caznic/app';
import type { ConfigDoc, NodeTypeDescriptor } from '../../../app/src/protocol/messages';
import { FakeDevice, DeviceErrorReply } from '../../../app/src/test/fake-device';
import { FIXTURE_DESCRIPTORS, defaultConfig } from '../../../app/src/test/catalog-fixture';

const DRIVERS: NodeTypeDescriptor[] = [
  driver('sht40', 'SHT40', ['0x44', '0x45'], [
    { id: 'temperature', name: 'Temperature', type: 'num', unit: '°C', range: [-40, 125], decimals: 1, widget: 'thermo' },
    { id: 'humidity', name: 'Humidity', type: 'num', unit: '%', range: [0, 100], decimals: 0, widget: 'bar' },
  ]),
  {
    ...driver('icm20948', 'Motion', ['0x68', '0x69'], [
      { id: 'pitch', name: 'Pitch', type: 'num', unit: '°', decimals: 0 },
      { id: 'roll', name: 'Roll', type: 'num', unit: '°', decimals: 0 },
    ]),
    dashboard: { widget: 'imu', ports: { pitch: 'pitch', roll: 'roll' } },
  },
  driver('vl53l1x', 'Distance', ['0x29'], [{ id: 'distance', name: 'Distance', type: 'num', unit: 'mm', range: [0, 400], decimals: 0, widget: 'spark' }]),
];

function driver(id: string, name: string, addr: string[], outputs: NodeTypeDescriptor['outputs']): NodeTypeDescriptor {
  return {
    type: `drv:${id}`,
    rev: 1,
    name,
    category: 'device',
    summary: `${name} (demo)`,
    source: 'driver',
    inputs: [],
    outputs,
    params: [{ id: 'addr', name: 'Address', type: 'addr', default: addr[0]! }],
    resources: ['i2c:none:{addr}'],
    driver: { id, version: '1.0.0', kind: 'sensor', i2c: { addr } },
  } as NodeTypeDescriptor;
}

const CATALOG = [...FIXTURE_DESCRIPTORS, ...DRIVERS];

/** What a scan finds: the three modules of the demo configuration plus a second motion sensor that is not used yet. */
const DEMO_BUS = [
  { addr: '0x29', matches: ['drv:vl53l1x'], used_by: 'distance' },
  { addr: '0x44', matches: ['drv:sht40'], used_by: 'climate' },
  { addr: '0x68', matches: ['drv:icm20948'], used_by: null },
  { addr: '0x69', matches: ['drv:icm20948'], used_by: 'motion' },
];

/** The app caches catalogs by hash, so the demo's hash follows its content (edits show up after a reload). */
const CATALOG_HASH = `demo-${contentHash(JSON.stringify(CATALOG))}`;

function contentHash(text: string): string {
  let h = 0;
  for (let i = 0; i < text.length; i++) h = (Math.imul(31, h) + text.charCodeAt(i)) | 0;
  return (h >>> 0).toString(16);
}

function demoConfig(): ConfigDoc {
  const doc = defaultConfig();
  doc.nodes.push(
    { id: 'climate', type: 'drv:sht40', params: { addr: '0x44' }, ui: { x: 920, y: 60, label: 'Climate' } },
    { id: 'motion', type: 'drv:icm20948', params: { addr: '0x69' }, ui: { x: 920, y: 260 } },
    { id: 'distance', type: 'drv:vl53l1x', params: { addr: '0x29' }, ui: { x: 920, y: 460 } },
  );
  return doc;
}

/** The little world the demo device simulates. */
class DemoModel {
  doc = demoConfig();
  stored = structuredClone(this.doc);
  preview = false;
  armed = false;
  stopped = false;
  g = 1;
  index = 0;
  level = 0;
  buttons: Record<string, boolean> = { trig: false, plus: false, minus: false };
  motor: 'off' | 'starting' | 'running' | 'stopping' = 'off';
  private stateSince = 0;

  map(): string[] {
    return this.doc.nodes.flatMap((node) => (CATALOG.find((d) => d.type === node.type)?.outputs ?? []).map((p) => `${node.id}.${p.id}`));
  }

  levels(): number[] {
    const value = this.doc.nodes.find((n) => n.type === 'levels')?.params?.levels;
    return Array.isArray(value) ? value : [30, 60, 100];
  }

  press(btn: string, down: boolean): void {
    const was = this.buttons[btn];
    this.buttons[btn] = down;
    if (!down || was) return;
    const count = this.levels().length;
    if (btn === 'plus') this.index = Math.min(count - 1, this.index + 1);
    if (btn === 'minus') this.index = Math.max(0, this.index - 1);
  }

  /** Advances the model by `dt` seconds. */
  step(now: number, dt: number): void {
    const outputsAllowed = !this.stopped && (!this.preview || this.armed);
    const request = this.buttons.trig === true && outputsAllowed;
    const target = request ? (this.levels()[this.index] ?? 0) : 0;
    const rate = target > this.level ? 200 : 120;
    this.level += Math.sign(target - this.level) * Math.min(Math.abs(target - this.level), rate * dt);
    this.updateMotorState(now, request);
  }

  private updateMotorState(now: number, request: boolean): void {
    const next =
      request && (this.motor === 'off' || this.motor === 'stopping') ? 'starting'
      : request && this.motor === 'starting' && now - this.stateSince > 300 ? 'running'
      : !request && (this.motor === 'running' || this.motor === 'starting') ? 'stopping'
      : !request && this.motor === 'stopping' && this.level < 0.5 ? 'off'
      : this.motor;
    if (next !== this.motor) {
      this.motor = next;
      this.stateSince = now;
    }
  }

  values(now: number): (number | boolean | string | null)[] {
    const t = now / 1000;
    const rpm = this.motor === 'off' ? 0 : this.level * 310;
    const byKey: Record<string, number | boolean | null> = {};
    for (const node of this.doc.nodes) {
      switch (node.type) {
        case 'button': {
          const down = this.buttons[String(node.params?.button ?? 'trig')] ?? false;
          Object.assign(byKey, { [`${node.id}.down`]: down, [`${node.id}.pressed`]: false, [`${node.id}.released`]: false });
          break;
        }
        case 'levels':
          Object.assign(byKey, { [`${node.id}.value`]: this.levels()[this.index] ?? 0, [`${node.id}.index`]: this.index });
          break;
        case 'motor':
          Object.assign(byKey, { [`${node.id}.rpm`]: this.motor === 'off' ? null : rpm, [`${node.id}.running`]: this.motor === 'running', [`${node.id}.level`]: this.level });
          break;
        case 'drv:sht40':
          Object.assign(byKey, { [`${node.id}.temperature`]: 23.4 + Math.sin(t / 7) * 0.8, [`${node.id}.humidity`]: 46 + Math.sin(t / 5) * 4 });
          break;
        case 'drv:icm20948':
          Object.assign(byKey, { [`${node.id}.pitch`]: Math.sin(t / 1.7) * 25, [`${node.id}.roll`]: Math.cos(t / 2.3) * 18 });
          break;
        case 'drv:vl53l1x':
          Object.assign(byKey, { [`${node.id}.distance`]: 180 + Math.sin(t * 1.3) * 90 + Math.sin(t * 4.1) * 15 });
          break;
      }
    }
    return this.map().map((key) => byKey[key] ?? null);
  }

  pixels(): string {
    const strip = this.doc.nodes.find((n) => n.type === 'led_strip');
    if (!strip) return '';
    const count = Number(strip.params?.count ?? 10);
    const fill = ((this.levels()[this.index] ?? 0) / 100) * count;
    return Array.from({ length: count }, (_, i) => (i < Math.floor(fill) ? 'FF5A00' : i < fill ? '7A2B00' : '000000')).join('');
  }

  sys(now: number): Record<string, unknown> {
    const running = this.motor !== 'off';
    const current = running ? 0.4 + this.level * 0.045 : 0.02;
    return {
      t: 'sys',
      ms: Math.round(now),
      cfg: this.stored.id,
      preview: this.preview,
      safety: { state: this.stopped ? 'stopped' : 'ok', faults: [], armed: this.armed, stopped: this.stopped },
      motor: this.motor,
      rails: { '3v3': true, '5v': true, mot: running, brush: this.buttons.trig === true && !this.stopped && (!this.preview || this.armed) },
      bat: { v: 24.6 - current * 0.08, i: current, src: 'bat' },
      temp: { ntc: 29 + this.level * 0.05, chip: 41.5, ina: 33 },
      tick_us: 310,
      tick_max_us: 720,
      i2c_err: 0,
    };
  }
}

/** Stored configurations, installed drivers and simulator plant values: enough to exercise the Device panel. */
class DemoStorage {
  readonly configs = new Map<string, ConfigDoc>();
  readonly installed = new Map<string, Record<string, unknown>>([
    ['scd41', { id: 'scd41', version: '0.3.0', name: 'CO2 (SCD41)', category: 'sensor', source: 'installed', in_use: false }],
  ]);
  plant: Record<string, unknown> = { battery_v: 24.6, ntc_c: 29, motor: { tacho: false, inertia_s: 0.6 }, fault: null, speed: 1 };
  devices = DEMO_BUS.map((d) => ({ driver: d.matches[0]!.slice(4), addr: d.addr }));

  constructor(active: ConfigDoc) {
    this.configs.set(active.id, active);
    const turbo = { ...structuredClone(active), id: 'turbo', name: 'Turbo', note: 'Higher levels for carpets' };
    this.configs.set(turbo.id, turbo);
  }

  list(active: string): Record<string, unknown> {
    const items = [...this.configs.values()].map((c) => ({ id: c.id, name: c.name, ...(c.note ? { note: c.note } : {}), size: JSON.stringify(c).length, builtin: c.id === 'default' }));
    return { active, items };
  }

  rename(id: string, name: string, newId?: string): ConfigDoc | null {
    const doc = this.configs.get(id);
    if (!doc) return null;
    this.configs.delete(id);
    const renamed = { ...doc, id: newId ?? id, name };
    this.configs.set(renamed.id, renamed);
    return renamed;
  }

  drivers(): unknown[] {
    const bundled = DRIVERS.map((d) => ({ id: d.driver!.id, version: '1.0.0', name: d.name, category: 'sensor', source: 'bundled', in_use: true }));
    return [...bundled, ...this.installed.values()];
  }

  install(text: string): Record<string, unknown> {
    const file = JSON.parse(text) as { id: string; version: string; name?: string };
    this.installed.set(file.id, { id: file.id, version: file.version, name: file.name ?? file.id, category: 'sensor', source: 'installed', in_use: false });
    return { id: file.id, version: file.version };
  }
}

/** A plausible `drv.test` answer: init and three polls of a temperature sensor, with a bus trace. */
function demoDriverTest(): Record<string, unknown> {
  const polls = [0, 1, 2].map((i) => ({ outputs: { temperature: 23.4 + i * 0.05, humidity: 41 }, ms: 9 }));
  const trace = [
    { phase: 'init', w: '94', ms: 1 },
    ...[0, 1, 2].flatMap((poll) => [
      { phase: 'poll', poll, w: 'fd', ms: 9 },
      { phase: 'poll', poll, r: '6a3f2b7c11e4', ms: 0 },
    ]),
  ];
  return { detect: true, init: { ok: true }, polls, trace };
}

/** Bytes for a raw read: a recognisable pattern, not real data. */
function demoBytes(n: number): string {
  return Array.from({ length: n }, (_, i) => ((0xa0 + i * 7) & 0xff).toString(16).padStart(2, '0')).join('');
}

class DemoDevice extends FakeDevice {
  override readonly info: FakeDevice['info'] = { kind: 'sim', label: 'Demo (dev only)' };
  private timers: ReturnType<typeof setInterval>[] = [];
  private readonly model = new DemoModel();
  private readonly storage = new DemoStorage(this.model.stored);
  private last = performance.now();
  private lastPixels = '';

  constructor() {
    // The handler runs only after construction, so the late-bound reference is safe.
    const self: { device?: DemoDevice } = {};
    super((cmd, args) => self.device!.answer(cmd, args));
    self.device = this;
  }

  override async close(): Promise<void> {
    this.timers.forEach(clearInterval);
    this.timers = [];
    await super.close();
  }

  private start(): void {
    if (this.timers.length) return;
    this.timers.push(setInterval(() => this.tick(), 50));
    this.timers.push(setInterval(() => this.emit(this.model.sys(performance.now())), 500));
    setTimeout(() => {
      this.log('info', 'boot: CaznicOS 0.1.0-demo on main-v2');
      this.log('info', `config: running "${this.model.stored.name}"`);
      this.log('warn', 'i2c: 0x68 answers but no module uses it');
    }, 300);
  }

  private log(lvl: string, msg: string): void {
    this.emit({ t: 'evt', k: 'log', lvl, msg });
  }

  private tick(): void {
    const now = performance.now();
    this.model.step(now, (now - this.last) / 1000);
    this.last = now;
    this.emit({ t: 'val', g: this.model.g, ms: Math.round(now), v: this.model.values(now) });
    const pixels = this.model.pixels();
    if (pixels !== this.lastPixels) {
      this.lastPixels = pixels;
      this.emit({ t: 'led', px: pixels });
    }
  }

  private answer(cmd: string, args: Record<string, unknown>): unknown {
    const m = this.model;
    switch (cmd) {
      case 'hello':
        this.start();
        return { proto: 1, fw: '0.1.0-demo', board: 'main-v2', name: 'Caznic-DEMO', caps: ['sim'], catalog_hash: CATALOG_HASH, control: true };
      case 'catalog.get':
        return this.stage(JSON.stringify(CATALOG));
      case 'drv.list':
        return this.storage.drivers();
      case 'cfg.list':
        return this.storage.list(m.stored.id);
      case 'graph.get':
        return { ...this.stage(JSON.stringify(m.doc)), g: m.g, preview: m.preview };
      case 'cfg.read':
        return this.stage(JSON.stringify(this.storage.configs.get(String(args.id)) ?? m.stored));
      case 'sys.get':
        return {
          name: 'Caznic-DEMO',
          protect: { current_a: 20, cells: 'auto', cell_min_v: 3.0, ntc_max_c: 80 },
          power: { sleep_after_min: 10 },
          ble: { mode: 'always' },
          flash_mb: 16,
          psram_mb: 8,
        };
      case 'sub.set':
        return { g: m.g, map: m.map() };
      case 'graph.status':
        return { g: m.g, nodes: m.doc.nodes.map((n) => ({ id: n.id, state: 'ok', resources: [] })) };
      case 'graph.load':
        return this.load(JSON.parse(this.uploaded(args.x)) as ConfigDoc);
      case 'graph.param': {
        const node = m.doc.nodes.find((n) => n.id === args.node);
        if (!node) throw new DeviceErrorReply('not_found', 'no such node');
        node.params = { ...node.params, [String(args.param)]: args.value as never };
        m.preview = true;
        return { g: m.g };
      }
      case 'cfg.write': {
        const doc = JSON.parse(this.uploaded(args.x)) as ConfigDoc;
        this.storage.configs.set(doc.id, doc);
        if (args.activate) this.activate(doc);
        return { id: doc.id };
      }
      case 'cfg.activate': {
        const doc = this.storage.configs.get(String(args.id));
        if (!doc) throw new DeviceErrorReply('not_found', 'no such configuration');
        this.activate(doc);
        return {};
      }
      case 'cfg.delete':
        this.storage.configs.delete(String(args.id));
        return {};
      case 'cfg.rename': {
        const renamed = this.storage.rename(String(args.id), String(args.name), args.new_id ? String(args.new_id) : undefined);
        if (renamed && m.stored.id === args.id) m.stored = renamed;
        return {};
      }
      case 'cfg.revert':
        return this.load(structuredClone(m.stored), false);
      case 'input.button':
        m.press(String(args.btn), Boolean(args.down));
        this.emit({ t: 'evt', k: 'button', btn: args.btn, down: Boolean(args.down), virtual: true });
        return {};
      case 'safety.stop':
        m.stopped = true;
        return {};
      case 'safety.reset':
        m.stopped = false;
        return {};
      case 'safety.arm':
        m.armed = Boolean(args.armed);
        return {};
      case 'sys.set':
        return {};
      case 'i2c.scan':
        return { bus: { sda: true, scl: true }, found: DEMO_BUS };
      case 'i2c.xfer':
        return { ...(args.r ? { r: demoBytes(Number(args.r)) } : {}), ms: 0.4 };
      case 'i2c.recover':
        return { sda: true, scl: true };
      case 'drv.read':
        return this.stage(JSON.stringify({ id: args.id, version: '1.0.0', name: String(args.id), i2c: { addr: ['0x44'] } }));
      case 'drv.check': {
        const file = JSON.parse(this.uploaded(args.x)) as { tests?: { name: string }[] };
        return { ok: true, problems: [], tests: (file.tests ?? []).map((test) => ({ name: test.name, pass: true })) };
      }
      case 'drv.test':
        return demoDriverTest();
      case 'drv.install':
        return this.storage.install(this.uploaded(args.x));
      case 'drv.remove':
        this.storage.installed.delete(String(args.id));
        return {};
      case 'sim.get':
        return { ...this.storage.plant, devices: this.storage.devices };
      case 'sim.set':
        Object.assign(this.storage.plant, args, args.motor ? { motor: { ...(this.storage.plant.motor as object), ...(args.motor as object) } } : {});
        return {};
      case 'sim.device.add':
        this.storage.devices.push({ driver: String(args.driver), addr: String(args.addr) });
        return {};
      case 'sim.device.remove':
        this.storage.devices = this.storage.devices.filter((d) => d.addr !== args.addr);
        return {};
      case 'sim.time':
        this.storage.plant.speed = args.speed;
        return {};
      default:
        return {};
    }
  }

  private activate(doc: ConfigDoc): void {
    this.model.stored = doc;
    this.load(structuredClone(doc), false);
    this.log('info', `config: running "${doc.name}"`);
  }

  private load(doc: ConfigDoc, preview = true): Record<string, unknown> {
    const m = this.model;
    m.doc = doc;
    m.preview = preview;
    if (!preview) m.armed = false;
    m.g += 1;
    this.emit({ t: 'evt', k: 'sub.map', g: m.g, map: m.map() });
    return { g: m.g, problems: [] };
  }
}

/** Offered as the "sim" transport in development, so "Try without a device" opens the demo. */
export function demoProvider(): TransportProvider {
  return {
    id: 'sim',
    availability: () => ({ ok: true }),
    pick: async () => new DemoDevice(),
  };
}
