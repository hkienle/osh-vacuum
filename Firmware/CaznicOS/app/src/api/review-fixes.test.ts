/**
 * M25 review fixes (R5 and the app parts of R7) against the real firmware core in the simulator, as
 * sim.integration.test.ts: the App API, session and client as the app runs them, nothing mocked.
 */
import { afterEach, beforeAll, beforeEach, describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { InProcessSimTransport, readSimWasm } from '@caznic/sim/node';
import { initApi, run } from './index';
import { history } from './edit';
import { getState, initialState, patch, useStore } from '../state/store';
import { setProviders } from '../device/transports';
import { getSession } from '../device/session';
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
/** Questions the app asked during a test, answered with yes (or with `answer`). */
const asked: { title: string; body: string }[] = [];
let answer = true;
const titles = () => asked.map((q) => q.title);
useConfirm.subscribe(({ pending }) => {
  if (!pending) return;
  asked.push({ title: pending.title, body: String(pending.body ?? '') });
  pending.resolve(answer);
});

beforeAll(async () => {
  wasm = await readSimWasm();
});

beforeEach(async () => {
  asked.length = 0;
  answer = true;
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

const armed = () => getState().device.sys?.safety.armed;
const errors = () => getState().graph.problems.filter((p) => p.severity === 'error');

describe('arming (R5-1)', () => {
  it('drops the arm when a preview adds an actuator, and asks before arming again, naming it', async () => {
    await until(() => getState().device.sys !== undefined);
    await run('graph.set_params', { node: 'speed', params: { levels: [20, 40, 80] } });
    await until(() => getState().graph.preview, 5000);
    await run('device.arm_outputs', { armed: true });
    expect(titles()).toEqual([]);  // motor and brush only: no question
    expect(armed()).toBe(true);

    await run('simulator.set', { add_device: { driver: 'modbus_relay4' } });
    const { id } = await run('graph.add_node', { type: 'drv:modbus_relay4' });
    await until(() => getState().device.nodeStatus[id]?.state === 'disarmed', 8000);
    expect(armed()).toBe(false);

    asked.length = 0;
    await run('device.arm_outputs', { armed: true });
    expect(titles()).toEqual(['Arm the outputs?']);
    expect(asked[0]!.body).toContain('the relays');
    expect(asked[0]!.body).not.toContain('safe bytes');  // Simple mode
    expect(armed()).toBe(true);
  }, 25_000);

  it('asks about what the device runs while the editor is behind it', async () => {
    await run('simulator.set', { add_device: { driver: 'modbus_relay4' } });
    const { id: relay } = await run('graph.add_node', { type: 'drv:modbus_relay4' });
    await until(() => getState().device.nodeStatus[relay] !== undefined, 8000);
    // An I2C address taken twice keeps the next edits off the device: it goes on running the relays.
    await run('graph.add_node', { type: 'drv:sht40' });
    await run('graph.add_node', { type: 'drv:sht40' });
    await run('graph.remove_nodes', { nodes: [relay] });
    await until(() => getState().graph.behind);
    expect(errors().length).toBeGreaterThan(0);

    asked.length = 0;
    await run('device.arm_outputs', { armed: true });
    expect(titles()).toEqual(['Arm the outputs?']);
    expect(asked[0]!.body).toContain('the relays');
  }, 25_000);
});

describe('settings (R5-2, R5-10)', () => {
  it('refuses a setting pinned only in the unsaved changes before sending it, and takes it after Apply', async () => {
    await run('graph.toggle_pin', { node: 'motor', param: 'ramp_down_s' });
    const field = (await run('settings.get', {})).groups.flatMap((g) => g.fields).find((f) => f.key === 'motor.ramp_down_s');
    expect(field).toMatchObject({ pending: expect.stringContaining('Apply') });
    await expect(run('settings.set', { values: { 'motor.ramp_down_s': 1 } })).rejects.toMatchObject({
      code: 'bad_args',
      message: expect.stringMatching(/is new in the unsaved changes: Apply first, then change it$/),
    });
    await expect(run('settings.reset', { keys: ['motor.ramp_down_s'] })).rejects.toMatchObject({ code: 'bad_args' });
    await run('configs.save', {});
    await run('settings.set', { values: { 'motor.ramp_down_s': 1 } });
    expect(getState().device.values?.values).toMatchObject({ 'motor.ramp_down_s': 1 });
  });

  it('says it is reconnecting instead of blaming the firmware', async () => {
    patch('connection', { status: 'reconnecting' });
    await expect(run('settings.set', { values: { 'motor.max_speed': 80 } })).rejects.toMatchObject({
      code: 'disconnected',
      message: expect.stringMatching(/^Reconnecting/),
    });
    patch('connection', { status: 'ready' });
  });
});

describe('device settings (R5-5, finding 14)', () => {
  it('asks before a limit goes past its default, whoever asks, and keeps limits read-only in Simple mode', async () => {
    await expect(run('device.set_settings', { protect: { current_a: 18 } })).rejects.toMatchObject({ code: 'refused' });
    await run('ui.set_mode', { mode: 'expert' });
    await run('device.set_settings', { protect: { current_a: 18 } });
    expect(titles()).toEqual([]);
    await run('device.set_settings', { protect: { current_a: 24 } });
    expect(titles()).toEqual(['Protect less than the default?']);
    expect(asked[0]!.body).toMatch(/^A current limit of 24 A goes past the default/);
    expect(getState().device.settings?.protect.current_a).toBe(24);

    await run('device.set_settings', { protect: { peak_a: 28, peak_ms: 300 } });  // within the defaults: no question
    expect(titles()).toEqual(['Protect less than the default?']);
    expect(getState().device.settings?.protect).toMatchObject({ peak_a: 28, peak_ms: 300 });
    await run('device.set_settings', { protect: { peak_a: 32, peak_ms: 800 } });
    expect(asked[1]!.body).toMatch(/^A peak limit of 32 A and peaks for up to 800 ms go past the default/);
    await expect(run('device.set_settings', { protect: { peak_a: 20 } })).rejects.toMatchObject({ code: 'bad_args' });  // below 24 A

    answer = false;
    await expect(run('device.set_settings', { protect: { cell_min_v: 2.8 } })).rejects.toMatchObject({ code: 'cancelled' });
    expect(getState().device.settings?.protect.cell_min_v).toBe(3);
  });

  it('shows a new device name everywhere at once', async () => {
    await run('device.set_settings', { name: 'Bench' });
    expect(getState().device.hello?.name).toBe('Bench');
  });
});

describe('editing (R5-6, R5-9, R5-8)', () => {
  it('starts a new undo step after undo, even for a quick edit of the same parameter', async () => {
    const levels = () => getState().graph.doc.nodes.find((n) => n.id === 'speed')?.params?.levels;
    const before = levels();
    await run('graph.set_params', { node: 'speed', params: { levels: [20, 40, 80] } });
    await run('graph.undo', {});
    await run('graph.set_params', { node: 'speed', params: { levels: [25, 50, 90] } });
    expect(getState().graph.canUndo).toBe(true);
    await run('graph.undo', {});
    expect(levels()).toEqual(before);
  });

  it('keeps the device menu on its display when the display is renamed', async () => {
    const { id } = await run('graph.add_node', { type: 'drv:ssd1306_128x64' });
    await run('graph.set_menu', { on: true, display: id });
    await run('graph.rename_node', { node: id, id: 'front_screen', label: 'Front screen' });
    expect(getState().graph.doc.menu).toEqual({ display: 'front_screen' });
    await run('graph.remove_nodes', { nodes: ['front_screen'] });
    expect(getState().graph.doc.menu).toBeUndefined();
  });

  it('finds the I2C conflict between the main segment and a channel before the device does', async () => {
    await run('graph.add_node', { type: 'drv:sht40' });
    await run('graph.add_node', { type: 'drv:sht40', params: { mux_ch: 0 } });
    expect(errors().map((p) => p.msg)).toContain('I2C address 0x44 on channel 0 is already used by "SHT40"');
  });

  it('lets a native custom block run once', async () => {
    await run('graph.add_node', { type: 'drv:bno085', params: { addr: '0x4A' } });
    await run('graph.add_node', { type: 'drv:bno085', params: { addr: '0x4B' } });
    expect(errors().map((p) => p.msg)).toContain('BNO085 runs natively and can be used once');
  });
});

describe('drivers (finding 10)', () => {
  it('reads the driver list page by page until an empty page', async () => {
    const pages: number[] = [];
    const write = sim.write.bind(sim);
    sim.write = async (bytes) => {
      for (const line of new TextDecoder().decode(bytes).split('\n')) {
        const msg = line.startsWith('{') ? (JSON.parse(line) as { cmd?: string; from?: number; a?: { from?: number } }) : {};
        if (msg.cmd === 'drv.list') pages.push(Number(msg.a?.from ?? msg.from ?? 0));
      }
      return write(bytes);
    };
    await getSession()!.refreshCatalog();
    const count = getState().catalog.drivers.length;
    expect(count).toBeGreaterThan(0);
    expect(pages[0]).toBe(0);
    expect(pages[pages.length - 1]).toBe(count);
    expect(getState().catalog.drivers.map((d) => d.id)).toContain('bno085');
  });

  it('says how to replace a driver that is installed already', async () => {
    const json = { ...JSON.parse(readFileSync(resolve(process.cwd(), '../drivers/sht40.json'), 'utf8')), id: 'sht40_twin' };
    await run('drivers.install', { json });
    await expect(run('drivers.install', { json })).rejects.toMatchObject({ code: 'exists', hint: expect.stringMatching(/Replace/) });
    await run('drivers.install', { json, force: true });
  }, 25_000);
});

describe('the simulator\'s own rules (R5-11)', () => {
  it('takes what the simulated board takes', async () => {
    await run('simulator.set', { ntc_c: null, battery_v: 30, motor: { inertia_s: 0.01 } });
    await run('simulator.set', { fault: 'rail_5v' });
    await run('simulator.set', { fault: null, speed: 1 });
  });
});

describe('unsaved edits (R5-4)', () => {
  let stopDrafts: () => void;
  beforeEach(() => {
    stopDrafts = watchDrafts(platform.prefs);
  });
  afterEach(() => stopDrafts());

  const keyOf = (configId: string) => draftKey(deviceOf(getState().device.hello)!, configId);
  const flushDrafts = () => window.dispatchEvent(new Event('pagehide'));

  async function restart(): Promise<void> {
    flushDrafts();
    await getSession()?.disconnect();
    useStore.setState(initialState());
    history.reset();
    sim = new InProcessSimTransport({ wasmBinary: wasm, realTime: true });
    await run('connection.connect', { transport: 'sim' });
  }

  it('brings back a new configuration that was never applied', async () => {
    const { id: osc } = await run('graph.add_node', { type: 'oscillator' });
    const created = await run('configs.new', { name: 'Bench test', copy: true });
    await restart();
    const { graph, device } = getState();
    expect(graph.doc.id).toBe(created.id);
    expect(graph.doc.nodes.map((n) => n.id)).toContain(osc);
    expect(graph.behind).toBe(true);
    expect(device.notice).toMatch(/back from last time/);
  }, 20_000);

  it('asks before a new configuration replaces unsaved changes, and forgets them on yes', async () => {
    await run('graph.add_node', { type: 'oscillator' });
    flushDrafts();
    expect(prefs.get(keyOf('default'))).toBeTruthy();
    await run('configs.new', { name: 'Empty one' });
    expect(titles()).toEqual(['Discard unsaved changes?']);
    flushDrafts();
    expect(prefs.get(keyOf('default'))).toBeNull();
  });

  it('asks before an opened file replaces unsaved changes', async () => {
    const text = JSON.stringify({ ...getState().graph.doc, id: 'from-file', name: 'From file' });
    await run('graph.add_node', { type: 'oscillator' });
    const open = platform.files.open;
    platform.files.open = async () => text;
    try {
      answer = false;
      await expect(run('configs.import_file', {})).rejects.toMatchObject({ code: 'cancelled' });
      expect(getState().graph.doc.id).toBe('default');
      answer = true;
      await run('configs.import_file', {});
      expect(getState().graph.doc.id).toBe('from-file');
      expect(titles()).toEqual(['Discard unsaved changes?', 'Discard unsaved changes?']);
    } finally {
      platform.files.open = open;
    }
  });
});
