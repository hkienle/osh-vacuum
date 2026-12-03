/**
 * One connection to one device, from handshake to disconnect (PLAN §7.3).
 *
 * On connect: hello → compatibility check → catalog (cached by hash) → drivers → configurations → running graph →
 * device settings → telemetry subscription → ready. Afterwards it routes every unsolicited frame into the store and the
 * live data, and reconnects for a short while when the transport drops unexpectedly (BLE hiccups).
 */
import type { Platform, Transport } from '../platform';
import { DeviceClient } from './client';
import { downloadText, uploadText } from './transfer';
import { AppError } from '../protocol/errors';
import {
  Catalog,
  ConfigList,
  DispFrame,
  DriverListItem,
  GraphGetResult,
  GraphStatus,
  HelloResult,
  LedFrame,
  SubSetResult,
  SysFrame,
  SysGetResult,
  ValFrame,
  type ConfigDoc,
  type NodeTypeDescriptor,
} from '../protocol/messages';
import { CatalogIndex } from '../model/catalog';
import { parseConfigText } from '../model/migrate';
import { validateConfig } from '../model/validate';
import { getState, patch } from '../state/store';
import { live } from '../state/live';
import { z } from 'zod';

/** Protocol versions this app speaks (current and previous, PLAN §6.5). */
export const SUPPORTED_PROTO = [1];
const RECONNECT_WINDOW_MS = 10_000;
const CLIENT_NAME = 'caznicos-app';

let current: DeviceSession | null = null;

/** The connected session, or null. */
export function getSession(): DeviceSession | null {
  return current;
}

/** The connected session; throws `disconnected` when there is none. */
export function requireSession(): DeviceSession {
  if (!current) throw new AppError('disconnected', 'No device is connected');
  return current;
}

export class DeviceSession {
  private clientRef: DeviceClient;
  private closedByApp = false;
  private reconnecting = false;

  private constructor(
    private readonly transport: Transport,
    private readonly platform: Platform,
  ) {
    this.clientRef = new DeviceClient(transport);
  }

  /** Opens the transport, runs the handshake and makes the session current. */
  static async connect(transport: Transport, platform: Platform, onStep: (step: string) => void): Promise<DeviceSession> {
    const session = new DeviceSession(transport, platform);
    onStep('Opening');
    await transport.open();
    session.client.start();
    try {
      await session.handshake(onStep);
    } catch (error) {
      await session.client.close();
      throw error;
    }
    current = session;
    return session;
  }

  get client(): DeviceClient {
    return this.clientRef;
  }

  get kind(): Transport['info']['kind'] {
    return this.transport.info.kind;
  }

  get label(): string {
    return this.transport.info.label;
  }

  /** Closes the connection on purpose. */
  async disconnect(): Promise<void> {
    this.closedByApp = true;
    if (current === this) current = null;
    await this.client.close();
    live.clear();
  }

  // -------------------------------------------------------------------------------------------------------------------
  // Handshake

  private async handshake(onStep: (step: string) => void): Promise<void> {
    this.attach();
    onStep('Handshake');
    const hello = await this.client.request('hello', { client: `${CLIENT_NAME} ${this.platform.version}`, control: true }, { schema: HelloResult });
    if (!SUPPORTED_PROTO.includes(hello.proto)) {
      throw new AppError('unsupported', hello.proto > Math.max(...SUPPORTED_PROTO)
        ? `This device runs newer firmware (${hello.fw}). Update the app.`
        : `This device runs old firmware (${hello.fw}). Update the firmware.`);
    }
    patch('device', { hello, nodeStatus: {}, log: [], notice: hello.boot_note ?? null });
    onStep('Catalog');
    await this.refreshCatalog(hello.catalog_hash);
    onStep('Configurations');
    await this.refreshConfigs();
    onStep('Running graph');
    await this.refreshGraph();
    await this.refreshSettings();
    onStep('Live data');
    await this.subscribe();
    await this.refreshStatus();
  }

  /** Wires the client's frames and close event into the app. */
  private attach(): void {
    this.client.on('frame', (frame) => this.handleFrame(frame));
    this.client.on('close', (reason) => void this.handleClose(reason));
  }

  // -------------------------------------------------------------------------------------------------------------------
  // Refreshers (also used by commands after changes)

  async refreshCatalog(hash?: string): Promise<void> {
    const key = hash ? `catalog:${hash}` : null;
    let descriptors = key ? await this.platform.prefs.get<NodeTypeDescriptor[]>(key) : undefined;
    if (!descriptors) {
      const handle = await this.client.request('catalog.get', {}, { schema: z.looseObject({ x: z.union([z.number(), z.string()]), size: z.number(), crc: z.string(), hash: z.string().optional() }) });
      descriptors = Catalog.parse(JSON.parse(await downloadText(this.client, handle)));
      if (key) await this.platform.prefs.set(key, descriptors);
    }
    const drivers = await this.client.request('drv.list', {}, { schema: z.array(DriverListItem) });
    patch('catalog', { index: new CatalogIndex(descriptors), hash: hash ?? null, drivers });
  }

  async refreshConfigs(): Promise<void> {
    const list = await this.client.request('cfg.list', {}, { schema: ConfigList });
    patch('configs', { items: list.items, active: list.active });
  }

  /** Loads the running graph into the editor and works out whether it differs from the stored configuration. */
  async refreshGraph(): Promise<void> {
    const handle = await this.client.request('graph.get', {}, { schema: GraphGetResult });
    const doc = parseConfigText(await downloadText(this.client, handle));
    const stored = handle.preview ? await this.storedActive() : doc;
    patch('configs', { stored });
    const catalog = getState().catalog.index;
    patch('graph', {
      doc,
      generation: handle.g,
      preview: handle.preview,
      problems: validateConfig(doc, catalog),
      deviceProblems: [],
      selection: [],
    });
  }

  private async storedActive(): Promise<ConfigDoc | null> {
    const active = getState().configs.active;
    return active ? this.readConfig(active) : null;
  }

  async readConfig(id: string): Promise<ConfigDoc> {
    const handle = await this.client.request('cfg.read', { id }, { schema: GraphGetResult.partial({ g: true, preview: true }) });
    return parseConfigText(await downloadText(this.client, handle));
  }

  async refreshSettings(): Promise<void> {
    const settings = await this.client.request('sys.get', {}, { schema: SysGetResult });
    patch('device', { settings });
  }

  async refreshStatus(): Promise<void> {
    const status = await this.client.request('graph.status', {}, { schema: GraphStatus });
    patch('device', { nodeStatus: Object.fromEntries(status.nodes.map((n) => [n.id, n])) });
  }

  /** Subscribes to all ports; USB carries more than BLE (the device caps the rate anyway). */
  async subscribe(): Promise<void> {
    const hz = this.kind === 'ble' ? 20 : 30;
    const sub = await this.client.request('sub.set', { ports: '*', hz, sys_hz: 2, leds: true, disp: true }, { schema: SubSetResult });
    live.setMap(sub.g, sub.map);
  }

  /** Uploads a document and runs a consuming command with its handle (`graph.load`, `cfg.write`, `drv.*`). */
  async sendDocument<T>(cmd: string, text: string, args: Record<string, unknown>, schema: z.ZodType<T>, timeoutMs = 8000): Promise<T> {
    const x = await uploadText(this.client, text);
    return this.client.request(cmd, { x, ...args }, { schema, timeoutMs });
  }

  // -------------------------------------------------------------------------------------------------------------------
  // Frames

  private handleFrame(frame: Record<string, unknown>): void {
    switch (frame.t) {
      case 'val': {
        const parsed = ValFrame.safeParse(frame);
        if (parsed.success) live.applyFrame(parsed.data);
        return;
      }
      case 'sys': {
        const parsed = SysFrame.safeParse(frame);
        if (parsed.success) this.applySys(parsed.data);
        return;
      }
      case 'led': {
        const parsed = LedFrame.safeParse(frame);
        if (parsed.success) live.setPixels(parsed.data.px);
        return;
      }
      case 'disp': {
        const parsed = DispFrame.safeParse(frame);
        if (parsed.success) live.setDisplay(parsed.data);
        return;
      }
      case 'evt':
        void this.handleEvent(frame).catch(() => undefined);
    }
  }

  private applySys(sys: SysFrame): void {
    patch('device', { sys });
    if (sys.preview !== getState().graph.preview) patch('graph', { preview: sys.preview });
  }

  private async handleEvent(event: Record<string, unknown>): Promise<void> {
    switch (event.k) {
      case 'sub.map':
        live.setMap(Number(event.g), (event.map as string[]) ?? []);
        return;
      case 'node':
        this.applyNodeEvent(event);
        return;
      case 'button': {
        // The real state, and whether the press came from an app or an AI (shown as a "virtual" tag).
        const down = Boolean(event.down);
        live.set(`@btn:${String(event.btn)}`, down);
        live.set(`@vbtn:${String(event.btn)}`, down && Boolean(event.virtual));
        return;
      }
      case 'log':
        this.appendLog(String(event.lvl ?? 'info'), String(event.msg ?? ''));
        return;
      case 'catalog.changed':
        await this.refreshCatalog(typeof event.hash === 'string' ? event.hash : undefined);
        return;
      case 'cfg.changed':
        await this.handleConfigChange(event);
        return;
      case 'graph.changed':
        if (Number(event.g) !== getState().graph.generation && !getState().graph.syncing) await this.refreshGraph();
        return;
      case 'session':
        patch('device', { notice: 'Another app took control of the device. Reconnect to take it back.' });
        return;
      default:
        this.appendLog('event', JSON.stringify(event));
    }
  }

  private applyNodeEvent(event: Record<string, unknown>): void {
    const id = String(event.node);
    const status = getState().device.nodeStatus;
    const previous = status[id] ?? { id, state: 'ok' as const, resources: [] };
    const next = { ...previous, state: event.state as typeof previous.state, err: event.err as typeof previous.err };
    patch('device', { nodeStatus: { ...status, [id]: next } });
  }

  private async handleConfigChange(event: Record<string, unknown>): Promise<void> {
    await this.refreshConfigs();
    if (event.reverted) {
      patch('device', { notice: 'The device dropped the unsaved preview and runs the stored configuration again.' });
      await this.refreshGraph();
    }
  }

  private appendLog(level: string, msg: string): void {
    const log = [...getState().device.log, { at: Date.now(), level, msg }].slice(-500);
    patch('device', { log });
  }

  // -------------------------------------------------------------------------------------------------------------------
  // Link loss

  private async handleClose(reason: string | undefined): Promise<void> {
    if (this.closedByApp || this.reconnecting) return;
    this.reconnecting = true;
    patch('connection', { status: 'reconnecting', error: reason ? { code: 'disconnected', message: reason } : null });
    const deadline = Date.now() + RECONNECT_WINDOW_MS;
    while (Date.now() < deadline && !this.closedByApp) {
      if (await this.tryReconnect()) {
        this.reconnecting = false;
        patch('connection', { status: 'ready', error: null });
        return;
      }
      await new Promise((resolve) => setTimeout(resolve, 1000));
    }
    this.reconnecting = false;
    if (current === this) current = null;
    patch('connection', { status: 'lost' });
  }

  private async tryReconnect(): Promise<boolean> {
    try {
      await this.transport.open();
      this.clientRef = new DeviceClient(this.transport);
      this.client.start();
      await this.handshake(() => undefined);
      return true;
    } catch {
      return false;
    }
  }
}
