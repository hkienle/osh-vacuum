/**
 * One connection to one device, from handshake to disconnect (PLAN §7.3).
 *
 * On connect: hello → compatibility check → catalog (cached by hash) → drivers → configurations → running graph →
 * device settings → telemetry subscription → ready. Afterwards it routes every unsolicited frame into the store and the
 * live data, and reconnects for a short while when the transport drops unexpectedly (BLE hiccups).
 */
import type { Platform, Transport } from '../platform';
import { DeviceClient } from './client';
import { downloadBytes, downloadText, dropSlot, uploadBytes, uploadText } from './transfer';
import { sha256Hex } from './package';
import { SerialQueue } from '../lib/serial-queue';
import { AppError } from '../protocol/errors';
import {
  Catalog,
  ConfigList,
  DispFrame,
  DriverListItem,
  GraphGetResult,
  GraphStatus,
  HardwareResult,
  HelloResult,
  LedFrame,
  SubSetResult,
  SysFrame,
  SysGetResult,
  ValFrame,
  ValuesResult,
  XferHandle,
  type ConfigDoc,
  type NodeStatus,
} from '../protocol/messages';
import { CatalogIndex } from '../model/catalog';
import { parseConfigText } from '../model/migrate';
import { validateConfig } from '../model/validate';
import { behaviourKey } from '../model/graph';
import { getState, patch } from '../state/store';
import { live } from '../state/live';
import { dropAllHolds } from './holds';
import { restoreDraft } from './drafts';
import { z } from 'zod';

/** Protocol versions this app speaks (current and previous, PLAN §6.5). */
export const SUPPORTED_PROTO = [1];
const RECONNECT_WINDOW_MS = 10_000;
const CLIENT_NAME = 'caznicos-app';
const CatalogHandle = XferHandle.extend({ hash: z.string().optional() });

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
  private resuming = false;
  /** The device stages one document at a time per session; transfers wait for each other. */
  private readonly transfers = new SerialQueue();
  /** Requests open right now that change the running graph (see `ownChange`). */
  private ownChanges = 0;
  /** A `graph.changed` generation that arrived while such a request was open. */
  private heldChange: number | null = null;
  /** Node events counted in arrival order, and the last one per node (see `refreshStatus`). */
  private nodeEvents = 0;
  private readonly lastNodeEvent = new Map<string, { n: number; state: NodeStatus['state']; err: NodeStatus['err'] }>();

  private constructor(
    private readonly transport: Transport,
    private readonly platform: Platform,
  ) {
    this.clientRef = new DeviceClient(transport);
  }

  /**
   * Opens the transport, runs the handshake and makes the session current. `resume` (connecting again after the link
   * was lost) keeps the log and the editor's unsaved edits when it is the same device.
   */
  static async connect(transport: Transport, platform: Platform, onStep: (step: string) => void, resume = false): Promise<DeviceSession> {
    const session = new DeviceSession(transport, platform);
    onStep('Opening');
    await transport.open();
    session.client.start();
    try {
      await session.handshake(onStep, resume);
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

  /**
   * Runs the handshake. After a link loss (`resume`) the log and the editor's unsaved edits are kept, if it is the
   * same device.
   */
  private async handshake(onStep: (step: string) => void, resume = false): Promise<void> {
    this.attach();
    onStep('Handshake');
    const before = getState().device.hello;
    const hello = await this.sayHello();
    const resumed = resume && before?.name === hello.name && before.board === hello.board;
    patch('device', { hello, nodeStatus: {}, notice: hello.boot_note ?? null, ...(resumed ? {} : { log: [] }) });
    onStep('Catalog');
    await this.refreshCatalog(hello.catalog_hash);
    onStep('Configurations');
    await this.refreshConfigs();
    onStep('Running graph');
    if (await this.refreshGraph({ keepEdits: resumed })) {
      patch('device', { notice: 'Reconnected. Your edits are kept in the editor; Send in the problems bar puts them on the device.' });
    } else if (!resumed) {
      await restoreDraft(this.platform.prefs, { unstored: true });
    }
    await this.refreshSettings();
    await this.refreshLayers();
    onStep('Live data');
    await this.subscribe();
    await this.refreshStatus();
  }

  /** `hello` (with control unless told otherwise), refused when the device speaks a protocol this app does not. */
  private async sayHello(control = true): Promise<HelloResult> {
    const hello = await this.client.request('hello', { client: `${CLIENT_NAME} ${this.platform.version}`, control }, { schema: HelloResult });
    if (SUPPORTED_PROTO.includes(hello.proto)) return hello;
    if (hello.proto > Math.max(...SUPPORTED_PROTO)) throw new AppError('fw_too_new', `This device runs newer firmware (${hello.fw}) than this app knows.`);
    throw new AppError('fw_too_old', `This device runs old firmware (${hello.fw}).`);
  }

  /** Takes control back after another app took it (`session` event). */
  async takeControl(): Promise<void> {
    patch('device', { hello: await this.sayHello() });
  }

  /** Wires the client's frames and close event into the app. */
  private attach(): void {
    this.client.on('frame', (frame) => this.handleFrame(frame));
    this.client.on('close', (reason) => void this.handleClose(reason));
  }

  // -------------------------------------------------------------------------------------------------------------------
  // Refreshers (also used by commands after changes)

  /**
   * Loads the node catalog: from the cache when `hash` names a version already seen, otherwise from the device. Without
   * a hash (after a driver was installed or removed) it always downloads and caches under the hash the device reports.
   */
  async refreshCatalog(hash?: string): Promise<void> {
    let descriptors = hash ? await this.cachedCatalog(hash) : null;
    let current = hash ?? null;
    if (!descriptors) {
      const { handle, text } = await this.fetchDocument('catalog.get', {}, CatalogHandle);
      descriptors = Catalog.parse(JSON.parse(text));
      current = handle.hash ?? hash ?? null;
      if (current) await this.platform.prefs.set(`catalog:${current}`, descriptors);
    }
    const drivers = await this.listDrivers();
    patch('catalog', { index: new CatalogIndex(descriptors, getState().device.hardware ?? {}), hash: current, drivers });
    const hello = getState().device.hello;
    if (hello && current && hello.catalog_hash !== current) patch('device', { hello: { ...hello, catalog_hash: current } });
  }

  /**
   * Every driver on the device. `drv.list` answers as many as fit one line, starting at `from`; the list ends with an
   * empty page (PROTOCOL.md). A page that adds nothing new ends it too, so a confused answer cannot loop.
   */
  private async listDrivers(): Promise<DriverListItem[]> {
    const drivers: DriverListItem[] = [];
    for (;;) {
      const page = await this.client.request('drv.list', { from: drivers.length }, { schema: z.array(DriverListItem) });
      if (!page.length || page.every((d) => drivers.some((known) => known.id === d.id))) return drivers;
      drivers.push(...page);
    }
  }

  /** A cached catalog, or null when there is none or it no longer parses (older app version, damaged storage). */
  private async cachedCatalog(hash: string): Promise<Catalog | null> {
    const cached = Catalog.safeParse(await this.platform.prefs.get<unknown>(`catalog:${hash}`).catch(() => undefined));
    return cached.success ? cached.data : null;
  }

  async refreshConfigs(): Promise<void> {
    const list = await this.client.request('cfg.list', {}, { schema: ConfigList });
    patch('configs', { items: list.items, truncated: list.truncated, active: list.active });
  }

  /**
   * Loads the running graph into the editor and works out whether it differs from the stored configuration. With
   * `keepEdits` an editor graph that differs from the device's stays, marked as not on the device; true then.
   */
  async refreshGraph(opts: { keepEdits?: boolean } = {}): Promise<boolean> {
    const { handle, text } = await this.fetchDocument('graph.get', {}, GraphGetResult);
    const doc = parseConfigText(text);
    const stored = handle.preview ? await this.storedActive() : doc;
    patch('configs', { stored });
    const working = getState().graph.doc;
    const device = { generation: handle.g, preview: handle.preview, deviceProblems: [] };
    if (opts.keepEdits && behaviourKey(working) !== behaviourKey(doc)) {
      patch('graph', { ...device, behind: true });
      return true;
    }
    const catalog = getState().catalog.index;
    patch('graph', { ...device, doc, behind: false, problems: validateConfig(doc, catalog, getState().device.hello?.limits), selection: [] });
    return false;
  }

  private async storedActive(): Promise<ConfigDoc | null> {
    const active = getState().configs.active;
    return active ? this.readConfig(active) : null;
  }

  async readConfig(id: string): Promise<ConfigDoc> {
    return parseConfigText((await this.fetchDocument('cfg.read', { id }, XferHandle)).text);
  }

  /** Device settings; a new name also goes where the header and the Device group read it (`hello.name`). */
  async refreshSettings(): Promise<void> {
    const settings = await this.client.request('sys.get', {}, { schema: SysGetResult });
    const hello = getState().device.hello;
    patch('device', { settings, ...(hello && hello.name !== settings.name ? { hello: { ...hello, name: settings.name } } : {}) });
  }

  /** The device keeps set values and a hardware profile (firmware with `values` in its caps). */
  get hasValues(): boolean {
    return Boolean(getState().device.hello?.caps.includes('values'));
  }

  /** Set values and the hardware profile; without them (older firmware) both are null and Settings edits the graph. */
  async refreshLayers(): Promise<void> {
    if (!this.hasValues) {
      patch('device', { values: null, hardware: null });
      patch('catalog', { index: getState().catalog.index.withHardware({}) });
      return;
    }
    await this.refreshHardware();
    await this.refreshValues();
  }

  async refreshValues(): Promise<void> {
    if (!this.hasValues) return;
    const result = await this.client.request('values.get', {}, { schema: ValuesResult });
    patch('device', { values: { cfg: result.cfg ?? null, values: result.values } });
  }

  async refreshHardware(): Promise<void> {
    if (!this.hasValues) return;
    this.applyHardware((await this.client.request('hw.get', {}, { schema: HardwareResult })).params);
  }

  /** Stores a hardware profile the device reported and lets the catalog use it (defaults, resources, validation). */
  applyHardware(hardware: Record<string, unknown>): void {
    const profile = HardwareResult.shape.params.parse(hardware);
    const index = getState().catalog.index.withHardware(profile);
    patch('device', { hardware: profile });
    patch('catalog', { index });
    patch('graph', { problems: validateConfig(getState().graph.doc, index, getState().device.hello?.limits) });
  }

  /**
   * Replaces the node states with a `graph.status` snapshot. A node event that arrived after the request went out wins:
   * the response can be handled after an event that came behind it in the same chunk (its `await` resumes later), and
   * events follow the device's order, so the last one is the current state.
   */
  async refreshStatus(): Promise<void> {
    const since = this.nodeEvents;
    const status = await this.client.request('graph.status', {}, { schema: GraphStatus });
    const merged = status.nodes.map((node) => {
      const event = this.lastNodeEvent.get(node.id);
      return event && event.n > since ? { ...node, state: event.state, err: event.err } : node;
    });
    patch('device', { nodeStatus: Object.fromEntries(merged.map((n) => [n.id, n])) });
  }

  /** Subscribes to all ports; USB carries more than BLE (the device caps the rate anyway). */
  async subscribe(): Promise<void> {
    const hz = this.kind === 'ble' ? 20 : 30;
    const sub = await this.client.request('sub.set', { ports: '*', hz, sys_hz: 2, leds: true, disp: true }, { schema: SubSetResult });
    live.setMap(sub.g, sub.map);
  }

  /** Uploads a document and runs a consuming command with its handle (`graph.load`, `cfg.write`, `drv.*`). */
  async sendDocument<T>(cmd: string, text: string, args: Record<string, unknown>, schema: z.ZodType<T>, timeoutMs = 8000): Promise<T> {
    return this.transfers.run(async () => {
      const x = await uploadText(this.client, text);
      return this.client.request(cmd, { x, ...args }, { schema, timeoutMs });
    });
  }

  /**
   * Uploads a code package, its manifest (`x`) and its module (`wasm`), and runs a consuming command (`drv.check`,
   * `drv.test`, `drv.install`) with both handles. The module names its SHA-256, so a device that holds it already skips
   * the upload. The device runs the package's code before it answers: 30 s by default (M23 contract §2.8).
   */
  async sendPackage<T>(cmd: string, manifest: string, wasm: Uint8Array, args: Record<string, unknown>, schema: z.ZodType<T>, timeoutMs = 30_000): Promise<T> {
    const sha256 = await sha256Hex(wasm);
    return this.transfers.run(async () => {
      const module = await uploadBytes(this.client, wasm, { sha256 });
      let x: string | number;
      try {
        x = await uploadText(this.client, manifest);
      } catch (error) {
        dropSlot(this.client, module.x);  // a staged module nobody consumes would hold a slot for 30 s
        throw error;
      }
      return this.client.request(cmd, { x, wasm: module.x, ...args }, { schema, timeoutMs });
    });
  }

  /** Runs a command that stages a document (`graph.get`, `cfg.read`, `catalog.get`, `drv.read`) and downloads it. */
  async fetchDocument<H extends XferHandle>(cmd: string, args: Record<string, unknown>, schema: z.ZodType<H>): Promise<{ handle: H; text: string }> {
    return this.transfers.run(async () => {
      const handle = await this.client.request(cmd, args, { schema });
      return { handle, text: await downloadText(this.client, handle) };
    });
  }

  /** The same for bytes (`drv.read` with `part: "wasm"`): a handle that names a SHA-256 is checked against it. */
  async fetchBytes<H extends XferHandle & { sha256?: string }>(cmd: string, args: Record<string, unknown>, schema: z.ZodType<H>): Promise<{ handle: H; bytes: Uint8Array }> {
    const fetched = await this.transfers.run(async () => {
      const handle = await this.client.request(cmd, args, { schema });
      return { handle, bytes: await downloadBytes(this.client, handle) };
    });
    if (fetched.handle.sha256 && (await sha256Hex(fetched.bytes)) !== fetched.handle.sha256.toLowerCase()) {
      throw new AppError('crc', 'The downloaded module does not match its SHA-256');
    }
    return fetched;
  }

  // -------------------------------------------------------------------------------------------------------------------
  // Graph changes this app causes itself

  /**
   * Runs `work`, a request that changes the running graph, plus storing its answer. The device announces every change
   * with `graph.changed`, possibly before that answer arrives; such an event is held until the work is done and then
   * compared with the generation the answer brought, so the app does not download the graph it has just sent.
   */
  async ownChange<T>(work: () => Promise<T>): Promise<T> {
    this.ownChanges++;
    try {
      return await work();
    } finally {
      this.ownChanges--;
      this.releaseHeldChange();
    }
  }

  private async onGraphChanged(g: number): Promise<void> {
    if (this.ownChanges > 0) {
      this.heldChange = g;
      return;
    }
    if (g !== getState().graph.generation) await this.refreshGraph({ keepEdits: getState().graph.behind });
  }

  private releaseHeldChange(): void {
    if (this.ownChanges > 0 || this.heldChange === null) return;
    const g = this.heldChange;
    this.heldChange = null;
    void this.onGraphChanged(g).catch(() => undefined);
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

  /**
   * The arm state as the device just reported it (its `armed` event, the answer to `safety.arm`), ahead of the next
   * `sys` frame: the switch and the next arm question must never go by an arm the device dropped (a swap that added an
   * actuator, STOP).
   */
  setArmed(armed: boolean): void {
    const sys = getState().device.sys;
    if (sys && sys.safety.armed !== armed) patch('device', { sys: { ...sys, safety: { ...sys.safety, armed } } });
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
        await this.onGraphChanged(Number(event.g));
        return;
      case 'session':
        if (event.what === 'expired') await this.resumeSession();
        else this.loseControl();
        return;
      case 'safety':
        if (event.what === 'armed') this.setArmed(Boolean(event.on));
        this.appendLog('event', JSON.stringify(event));
        return;
      default:
        this.appendLog('event', JSON.stringify(event));
    }
  }

  /**
   * The device ended this app's session after 3 s without a request (the app was stalled or throttled) or after a USB
   * blip the app's port never saw, and says so at the next request. The link is still up, so no reconnect: hello again, with control if the app had it, and subscribe
   * again, before the unsaved preview reverts (10 s after the session ended).
   */
  private async resumeSession(): Promise<void> {
    if (this.resuming) return;
    this.resuming = true;
    try {
      // The device let go of held buttons and forced values with the session; do not send them again.
      dropAllHolds();
      const hadControl = getState().device.hello?.control !== false;
      const hello = await this.sayHello(hadControl);
      patch('device', { hello: { ...getState().device.hello, ...hello } });
      await this.subscribe();
      await this.refreshStatus();
      this.appendLog('event', 'The device had ended the session after a silence; the app said hello again.');
    } catch (error) {
      this.appendLog('error', `Could not resume the session: ${error instanceof Error ? error.message : String(error)}`);
    } finally {
      this.resuming = false;
    }
  }

  /** Another app took control: controls switch to read-only until the user takes it back. */
  private loseControl(): void {
    const hello = getState().device.hello;
    if (hello) patch('device', { hello: { ...hello, control: false } });
    patch('device', { notice: 'Another app took control of the device. Take it back from the link chip in the header.' });
  }

  private applyNodeEvent(event: Record<string, unknown>): void {
    const id = String(event.node);
    const status = getState().device.nodeStatus;
    const previous = status[id] ?? { id, state: 'ok' as const, resources: [] };
    const next = { ...previous, state: event.state as typeof previous.state, err: event.err as typeof previous.err };
    this.lastNodeEvent.set(id, { n: ++this.nodeEvents, state: next.state, err: next.err });
    patch('device', { nodeStatus: { ...status, [id]: next } });
  }

  private async handleConfigChange(event: Record<string, unknown>): Promise<void> {
    if (event.what === 'values') return this.refreshValues();
    if (event.what === 'hardware') return this.refreshHardware();
    await this.refreshConfigs();
    if (event.what === 'active' || event.what === 'list') await this.refreshValues();  // a rename takes them along
    if (event.reverted) {
      // The device gave up the preview (it lost the link for a moment); what was being edited stays in the editor.
      const kept = await this.refreshGraph({ keepEdits: true });
      patch('device', {
        notice: kept
          ? 'The device went back to the stored configuration. Your edits are kept in the editor; Send in the problems bar puts them back.'
          : 'The device dropped the unsaved preview and runs the stored configuration again.',
      });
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
    // The device let go of held buttons and forced values when the link dropped; do not send them again afterwards.
    dropAllHolds();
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
    if (this.closedByApp) return;
    // Give the port free: a transport left open would block the next connect (web serial) or hold the device (desktop).
    await this.transport.close().catch(() => undefined);
    if (current === this) current = null;
    patch('connection', { status: 'lost' });
  }

  /** One reconnect attempt. A failed attempt closes what it opened, so the next one starts clean. */
  private async tryReconnect(): Promise<boolean> {
    try {
      await this.transport.open();
      this.clientRef = new DeviceClient(this.transport);
      this.client.start();
      await this.handshake(() => undefined, true);
      return true;
    } catch {
      await this.client.close();
      await this.transport.close().catch(() => undefined);
      return false;
    }
  }
}
