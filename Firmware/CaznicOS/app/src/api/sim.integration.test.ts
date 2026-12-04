/**
 * Simulator integration (PLAN §10.2): the app's real App API, session, client and transfer code against the real
 * firmware core compiled to WebAssembly, on a virtual board running in real time. Nothing here is mocked.
 */
import { afterEach, beforeAll, beforeEach, describe, expect, it } from 'vitest';
import { InProcessSimTransport, readSimWasm } from '@caznic/sim/node';
import { initApi, run } from './index';
import { history } from './edit';
import { getState, initialState, useStore } from '../state/store';
import { live } from '../state/live';
import { setProviders } from '../device/transports';
import { getSession } from '../device/session';
import { isUnsaved } from './commands/graph';
import { useConfirm } from '../state/confirm';
import { deviceOf, draftKey, watchDrafts } from '../device/drafts';
import type { Platform } from '../platform';

const prefs = new Map<string, unknown>();
const platform: Platform = {
  kind: 'web',
  version: '0.0.0-test',
  transports: [],
  flasher: null,
  mcp: null,
  files: { save: async () => undefined, open: async () => null },
  prefs: { get: async <T>(key: string) => prefs.get(key) as T | undefined, set: async (key, value) => void prefs.set(key, value) },
  openExternal: () => undefined,
};

initApi(platform);

let wasm: ArrayBuffer;
let sim: InProcessSimTransport;
/** Questions the app asked the person during a test, answered with yes (the dialogs themselves are tested elsewhere). */
const asked: string[] = [];
useConfirm.subscribe(({ pending }) => {
  if (!pending) return;
  asked.push(pending.title);
  pending.resolve(true);
});

beforeAll(async () => {
  wasm = await readSimWasm();
});

beforeEach(async () => {
  asked.length = 0;
  useStore.setState(initialState());
  history.reset();
  prefs.clear();
  sim = new InProcessSimTransport({ wasmBinary: wasm, realTime: true });
  setProviders([{ id: 'sim', availability: () => ({ ok: true }), pick: async () => sim }]);
  await run('connection.connect', { transport: 'sim' });
});

afterEach(async () => {
  await getSession()?.disconnect();
});

async function until(condition: () => boolean | Promise<boolean>, timeoutMs = 3000): Promise<void> {
  const deadline = Date.now() + timeoutMs;
  while (!(await condition())) {
    if (Date.now() > deadline) throw new Error('condition not met in time');
    await new Promise((r) => setTimeout(r, 20));
  }
}

async function liveValue(port: string): Promise<unknown> {
  const { values } = await run('live.read', { ports: [port] });
  return (values as Record<string, unknown>)[port];
}

/** Waits until the device runs `port` of the working graph (an edit reaches it a moment later). */
async function untilRunning(port: string): Promise<void> {
  await until(() => liveValue(port).then(
    () => true,
    () => false,
  ));
}

describe('app against the simulated device', () => {
  it('connects: handshake, the device catalog and the running graph', () => {
    const state = getState();
    expect(state.connection.status).toBe('ready');
    expect(state.device.hello?.caps).toContain('sim');
    expect(state.catalog.index.get('motor')).toBeDefined();
    expect(state.catalog.index.get('drv:sht40')).toBeDefined();
    expect(state.graph.doc.nodes.map((n) => n.id)).toEqual(expect.arrayContaining(['trig', 'speed', 'motor', 'leds']));
    expect(state.graph.problems.filter((p) => p.severity === 'error')).toEqual([]);
  });

  it('previews a parameter edit live and stores it on the device with Apply', async () => {
    await run('graph.set_params', { node: 'speed', params: { levels: [20, 40, 80] } });
    await until(async () => (await liveValue('speed.value')) === 20);
    expect(getState().graph.behind).toBe(false);
    await run('configs.save', {});
    const stored = await run('configs.get', { id: 'default' });
    expect(stored.nodes.find((n) => n.id === 'speed')?.params?.levels).toEqual([20, 40, 80]);
  });

  it('runs the motor while TRIG is held and reports it', async () => {
    await run('live.button_down', { button: 'trig' });
    await until(async () => (await liveValue('motor.running')) === true);
    await until(async () => Number(await liveValue('motor.level')) > 0);
    await run('live.button_up', { button: 'trig' });
    await until(async () => Number(await liveValue('motor.level')) === 0);
  });

  it('holds a dashboard button while pressed and changes a dashboard choice as a set value', async () => {
    const { id: button } = await run('graph.add_node', { type: 'ctl_button' });
    await untilRunning(`${button}.down`);
    await run('live.control_down', { node: button });
    await until(async () => (await liveValue(`${button}.down`)) === true);
    await run('live.control_up', { node: button });
    await until(async () => (await liveValue(`${button}.down`)) === false);
    const { id: choice } = await run('graph.add_node', { type: 'ctl_choice' });
    await untilRunning(`${choice}.text`);
    await until(async () => (await liveValue(`${choice}.text`)) === 'Eco');
    await run('settings.set', { values: { [`${choice}.value`]: 2 } });
    await until(async () => (await liveValue(`${choice}.text`)) === 'Turbo');
    expect(getState().graph.doc.nodes.find((n) => n.id === choice)?.params?.value).toBeUndefined();
  });

  it('stores a new configuration on the device and switches between configurations', async () => {
    const created = await run('configs.new', { name: 'Bench test', copy: true });
    await run('configs.save', {});
    const names = async () => (await run('configs.list', {})).items.map((c) => c.name);
    expect(await names()).toEqual(expect.arrayContaining(['Default', 'Bench test']));
    expect(getState().configs.active).toBe(created.id);
    await run('configs.activate', { id: 'default' });
    expect(getState().configs.active).toBe('default');
    await run('configs.delete', { id: created.id });
    expect(await names()).not.toContain('Bench test');
    expect(asked).toEqual(['Delete "Bench test"?']);
  });

  it('finds an attached fake Qwiic device on the bus', async () => {
    await run('simulator.set', { add_device: { driver: 'sht40', addr: '0x44' } });
    const scan = await run('i2c.scan', {});
    const sht = scan.found.find((f) => f.addr === '0x44');
    expect(sht?.matches).toContain('sht40');
    // "On the bus" offers it as a module (the device names drivers by id, the graph by node type).
    const { busEntries } = await import('../ui/editor/Palette');
    const offered = busEntries(scan.found, getState().catalog.index, getState().graph.doc);
    expect(offered.map((e) => e.descriptor.type)).toContain('drv:sht40');
  });

  it('runs J40 modules: a CO₂ sensor on the UART after one question, a thermocouple on SPI', async () => {
    await run('simulator.set', { add_device: { driver: 'mhz19' } });
    await run('simulator.set', { add_device: { driver: 'max31855' } });
    const { id: air } = await run('graph.add_node', { type: 'drv:mhz19' });
    expect(asked).toEqual(['Use the J40 UART?']);
    const { id: probe } = await run('graph.add_node', { type: 'drv:max31855' });
    await untilRunning(`${probe}.temperature`);
    await until(async () => (await liveValue(`${air}.co2`)) === 800, 8000);
    await until(async () => (await liveValue(`${probe}.temperature`)) === 25, 8000);
    await run('configs.save', {});
    expect(asked).toEqual(['Use the J40 UART?']);  // once: the app remembers the answer
    const state = (await run('simulator.get', {})) as { devices: { driver: string; bus?: string }[] };
    expect(state.devices.map((d) => `${d.driver}/${d.bus}`).sort()).toEqual(['max31855/spi', 'mhz19/uart']);
    await run('simulator.set', { remove_device: { uart: true } });
    await until(() => getState().device.nodeStatus[air]?.state === 'missing', 10_000);
  }, 25_000);

  it('holds an actuator in an unarmed preview, asks before arming it and holds it again on STOP', async () => {
    const state = (id: string) => getState().device.nodeStatus[id]?.state;
    await run('simulator.set', { add_device: { driver: 'modbus_relay4' } });
    const { id } = await run('graph.add_node', { type: 'drv:modbus_relay4' });
    expect(asked).toEqual(['Use the J40 UART?']);
    await until(() => state(id) === 'disarmed', 5000);  // the preview is not armed: safe bytes, then nothing
    await run('device.arm_outputs', { armed: true });
    expect(asked).toEqual(['Use the J40 UART?', 'Arm the outputs?']);
    await until(() => state(id) === 'ok', 5000);
    await until(async () => (await liveValue(`${id}.on1`)) === false, 5000);
    await run('device.stop', {});
    await until(() => state(id) === 'disarmed', 5000);
    await until(async () => (await liveValue(`${id}.on1`)) === null, 5000);  // its poll would send: no relay states while held
    await run('device.reset_stop', {});
    await until(() => state(id) === 'ok', 5000);
  }, 25_000);

  it('explores J40 modules with raw transfers and records a test vector from the UART', async () => {
    await run('simulator.set', { add_device: { driver: 'mhz19' } });
    await run('simulator.set', { add_device: { driver: 'max31855', cs: 'io2' } });
    expect(await run('uart.transfer', { baud: 9600, send: 'ff 01 86 00 00 00 00 00 79', receive: 9 })).toMatchObject({
      rx: 'FF 86 03 20 3C 00 00 00 1B',
      got: 9,
      timeout: false,
    });
    expect((await run('spi.transfer', { cs: 'io2', read: 4 })).r).toBe('01 90 17 80');
    const test = await run('drivers.test', { id: 'mhz19', polls: 1, as_test_vector: true });
    const vector = (test as { test_vector?: { init: string[]; poll: string[] } }).test_vector;
    expect(vector?.init).toEqual(['tx FF 01 79 A0 00 00 00 00 E6']);
    expect(vector?.poll).toEqual(['tx FF 01 86 00 00 00 00 00 79', 'rx FF 86 03 20 3C 00 00 00 1B']);
  });

  it('checks a bundled driver file in the device', async () => {
    const { driver } = await run('drivers.get', { id: 'sht40' });
    const result = await run('drivers.validate', { json: JSON.stringify(driver) });
    expect(result.ok).toBe(true);
  });

  it('runs a Qwiic module found on the bus, reports it missing when unplugged and recovers when plugged back', async () => {
    const plug = () => run('simulator.set', { add_device: { driver: 'sht40', addr: '0x44' } });
    const state = (id: string) => getState().device.nodeStatus[id]?.state;
    await plug();
    const { busEntries } = await import('../ui/editor/Palette');
    const [entry] = busEntries((await run('i2c.scan', { detect: true })).found, getState().catalog.index, getState().graph.doc);
    const { id } = await run('graph.add_node', { type: entry!.descriptor.type, params: entry!.params });
    await until(() => state(id) === 'ok');
    await until(async () => typeof (await liveValue(`${id}.temperature`)) === 'number');

    await run('simulator.set', { remove_device: { addr: '0x44' } });
    await until(() => state(id) === 'missing');
    await until(async () => (await liveValue(`${id}.temperature`)) === null);

    await plug();
    await until(() => state(id) === 'ok', 6000);
    await until(async () => typeof (await liveValue(`${id}.temperature`)) === 'number');
  }, 15_000);

  it('finds a module behind a multiplexer nobody declared and runs it once added', async () => {
    await run('simulator.set', { add_device: { driver: 'sht40', addr: '0x44', mux_ch: 1 } });
    const scan = await run('i2c.scan', { detect: true });
    expect(scan.mux).toEqual({ addr: '0x70', configured: false });
    const { busEntries } = await import('../ui/editor/Palette');
    const [entry] = busEntries(scan.found, getState().catalog.index, getState().graph.doc);
    expect(entry).toMatchObject({ params: { addr: '0x44', mux_ch: 1 }, where: '0x44 · ch 1' });
    const { id, ok } = await run('graph.add_node', { type: entry!.descriptor.type, params: entry!.params });
    expect(ok).toBe(true);
    expect(getState().graph.doc.i2c?.mux).toBe('0x70');
    await until(() => getState().device.nodeStatus[id]?.state === 'ok', 4000);
    await until(async () => typeof (await liveValue(`${id}.temperature`)) === 'number');
    expect((await run('i2c.scan', {})).mux).toEqual({ addr: '0x70', configured: true });
  }, 15_000);

  it('identifies the RGB matrix by its chip and runs it from "On the bus"', async () => {
    await run('simulator.set', { add_device: { driver: 'is31fl3741', addr: '0x31' } });
    const scan = await run('i2c.scan', { detect: true });
    const found = scan.found.find((f) => f.addr === '0x31');
    expect(found?.matches).toEqual(['is31fl3741']); // the NeoSlider shares the address, its detect says no
    const { busEntries } = await import('../ui/editor/Palette');
    const [entry] = busEntries([found!], getState().catalog.index, getState().graph.doc);
    expect(entry).toMatchObject({ descriptor: { type: 'is31fl3741' }, params: { addr: '0x31' } });
    const { id, ok } = await run('graph.add_node', { type: entry!.descriptor.type, params: { ...entry!.params, mode: 'fill', color: '#00FF00' } });
    expect(ok).toBe(true);
    await until(() => getState().device.nodeStatus[id]?.state === 'ok', 4000);
    // the dashboard's mirror: 13 × 9 pixels in the chosen colour (level 100 %), before brightness
    await until(() => live.getDisplay(id)?.px?.length === 13 * 9 * 6, 4000);
    const frame = live.getDisplay(id)!;
    expect(frame.w).toBe(13);
    expect(new Set(frame.px!.match(/.{6}/g))).toEqual(new Set(['00FF00']));
  }, 15_000);
});

describe('settings and My vacuum on the simulated device', () => {
  const setting = async (key: string) =>
    (await run('settings.get', {})).groups.flatMap((g) => g.fields).find((f) => f.key === key);

  it('keeps a changed setting on the device without changing the configuration, until it is reset', async () => {
    await run('settings.set', { values: { 'speed.levels': [40, 70, 100] } });
    await until(async () => (await liveValue('speed.value')) === 40);
    expect(getState().device.values).toEqual({ cfg: 'default', values: { 'speed.levels': [40, 70, 100] } });
    expect(await setting('speed.levels')).toMatchObject({ value: [40, 70, 100], default: [30, 60, 100], set: true });
    expect(isUnsaved()).toBe(false);
    expect(getState().graph.doc.nodes.find((n) => n.id === 'speed')?.params?.levels).toEqual([30, 60, 100]);

    await run('settings.reset', { keys: ['speed.levels'] });
    await until(async () => (await liveValue('speed.value')) === 30);
    expect(getState().device.values?.values).toEqual({});
  });

  it('refuses what is no setting of the configuration', async () => {
    await expect(run('settings.set', { values: { 'leds.count': 20 } })).rejects.toMatchObject({ code: 'bad_args', message: expect.stringMatching(/hardware_set/) });
    await expect(run('settings.set', { values: { 'motor.ramp_down_s': 1 } })).rejects.toMatchObject({ code: 'bad_args' });
    await expect(run('settings.set', { values: { 'motor.max_speed': 150 } })).rejects.toMatchObject({ code: 'bad_args' });
    expect(getState().device.values?.values).toEqual({});
  });

  it('drops a changed setting that the applied configuration no longer has, and says which', async () => {
    await run('settings.set', { values: { 'speed.levels': [40, 70, 100], 'motor.max_speed': 80 } });
    await run('graph.toggle_pin', { node: 'speed', param: 'levels' });
    const saved = await run('configs.save', {});
    expect(saved).toMatchObject({ dropped_settings: ['speed.levels'] });
    expect(getState().device.values?.values).toEqual({ 'motor.max_speed': 80 });
    await until(async () => (await liveValue('speed.value')) === 30);
  });

  it('makes a changed setting the configuration\'s default', async () => {
    await run('settings.set', { values: { 'speed.levels': [40, 70, 100] } });
    await run('settings.use_as_default', { keys: ['speed.levels'] });
    expect(isUnsaved()).toBe(true);
    await run('configs.save', {});
    expect(getState().device.values?.values).toEqual({});
    const stored = await run('configs.get', { id: 'default' });
    expect(stored.nodes.find((n) => n.id === 'speed')?.params?.levels).toEqual([40, 70, 100]);
    expect(await liveValue('speed.value')).toBe(40);
  });

  it('changes My vacuum for every configuration without touching the configuration', async () => {
    const generation = getState().graph.generation;
    await run('hardware.set', { values: { 'led_strip.count': 24 } });
    expect(getState().device.hardware).toEqual({ 'led_strip.count': 24 });
    expect(getState().graph.generation).toBeGreaterThan(generation);
    expect(getState().catalog.index.defaults('led_strip').count).toBe(24);
    expect(isUnsaved()).toBe(false);
    const field = (await run('hardware.get', {})).groups.find((g) => g.type === 'led_strip')?.fields.find((f) => f.key === 'led_strip.count');
    expect(field).toMatchObject({ value: 24 });
    expect(field).not.toHaveProperty('default');

    await run('hardware.set', { values: { 'led_strip.count': null } });
    expect(getState().device.hardware).toEqual({});
    await expect(run('hardware.set', { values: { 'motor.max_speed': 50 } })).rejects.toMatchObject({ code: 'bad_args' });
  });

  it('moves a hardware value of an applied configuration into My vacuum', async () => {
    await run('graph.set_params', { node: 'leds', params: { count: 30 } });
    await run('configs.save', {});
    await until(() => getState().device.hardware?.['led_strip.count'] === 30);
    expect(getState().graph.doc.nodes.find((n) => n.id === 'leds')?.params?.count).toBeUndefined();
    expect(isUnsaved()).toBe(false);
    const stored = await run('configs.get', { id: 'default' });
    expect(stored.nodes.find((n) => n.id === 'leds')?.params?.count).toBeUndefined();
  });

  it('shows the last known settings read-only once the device is gone', async () => {
    await run('settings.set', { values: { 'motor.max_speed': 80 } });
    await getSession()?.disconnect();
    expect(getState().device.values?.values).toEqual({ 'motor.max_speed': 80 });
    await expect(run('settings.set', { values: { 'motor.max_speed': 70 } })).rejects.toMatchObject({ code: 'disconnected' });
  });
});

describe('unsaved edits outlive the app', () => {
  let stopDrafts: () => void;
  beforeEach(() => {
    stopDrafts = watchDrafts(platform.prefs);
  });
  afterEach(() => stopDrafts());

  const keyOf = (configId: string) => draftKey(deviceOf(getState().device.hello)!, configId);
  /** Writes what is waiting, as the page does when it is hidden or unloaded. */
  const flushDrafts = () => window.dispatchEvent(new Event('pagehide'));

  /** Like a reload: the app starts empty and connects again (to a device that, like a real one, dropped the preview). */
  async function restart(): Promise<void> {
    flushDrafts();
    await getSession()?.disconnect();
    useStore.setState(initialState());
    history.reset();
    sim = new InProcessSimTransport({ wasmBinary: wasm, realTime: true });
    await run('connection.connect', { transport: 'sim' });
  }

  it('brings the edits back into the editor after a reload, marked as not on the device until Send', async () => {
    const { id } = await run('graph.add_node', { type: 'oscillator' });
    await restart();
    const { graph, device } = getState();
    expect(graph.doc.nodes.map((n) => n.id)).toContain(id);
    expect(graph.behind).toBe(true);
    expect(device.notice).toMatch(/back from last time/);
    await run('graph.send', {});
    expect(getState().graph.behind).toBe(false);
    await until(() => getState().graph.preview); // the device runs it as a preview now
  });

  it('ends the draft with Apply and with Revert', async () => {
    await run('graph.add_node', { type: 'oscillator' });
    flushDrafts();
    expect(prefs.get(keyOf('default'))).toMatchObject({ doc: { id: 'default' } });
    await run('configs.save', {});
    flushDrafts();
    expect(prefs.get(keyOf('default'))).toBeNull();

    await run('graph.add_node', { type: 'oscillator' });
    flushDrafts();
    expect(prefs.get(keyOf('default'))).not.toBeNull();
    await run('configs.revert', {});
    flushDrafts();
    expect(prefs.get(keyOf('default'))).toBeNull();
  });

  it('moves the draft along when the edits become a new configuration', async () => {
    await run('graph.add_node', { type: 'oscillator' });
    const created = await run('configs.new', { name: 'Bench test', copy: true });
    flushDrafts();
    expect(prefs.get(keyOf('default'))).toBeNull();
    expect(prefs.get(keyOf(created.id))).toMatchObject({ doc: { id: created.id } });
  });

  it('leaves a stored configuration alone when nothing was changed', async () => {
    await restart();
    expect(getState().graph.behind).toBe(false);
    expect(getState().device.notice ?? '').not.toMatch(/back from last time/);
    expect(prefs.has(keyOf('default'))).toBe(false);
  });
});
