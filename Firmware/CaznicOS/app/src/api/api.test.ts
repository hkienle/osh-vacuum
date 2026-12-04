import { beforeEach, describe, expect, it } from 'vitest';
import { getRegistry, initApi, run } from './index';
import { history } from './edit';
import { getState, initialState, patch, useStore } from '../state/store';
import { setProviders } from '../device/transports';
import { getSession } from '../device/session';
import { FakeDevice, type Handler } from '../test/fake-device';
import { FIXTURE_DESCRIPTORS, defaultConfig, fixtureCatalog } from '../test/catalog-fixture';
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

beforeEach(async () => {
  await getSession()?.disconnect();
  useStore.setState(initialState());
  history.reset();
  prefs.clear();
});

describe('App API without a device', () => {
  beforeEach(() => {
    patch('catalog', { index: fixtureCatalog() });
    patch('graph', { doc: defaultConfig() });
  });

  it('edits the working graph and logs the activity', async () => {
    const added = await run('graph.add_node', { type: 'map_range', near: 'speed' });
    expect(added.id).toBe('map_range');
    await run('graph.connect', { from: 'speed.value', to: 'map_range.in' });
    expect(getState().graph.doc.links).toContainEqual(['speed.value', 'map_range.in']);
    expect(getState().activity.map((a) => a.command)).toEqual(['graph.add_node', 'graph.connect']);
  });

  it('describes edits in plain words for Simple mode, with ids for Expert mode', async () => {
    await run('graph.set_params', { node: 'motor', params: { max_speed: 80, protocol: 'servo' } });
    await run('graph.remove_nodes', { nodes: ['brush'] });
    const [params, removed] = getState().activity;
    expect(params).toMatchObject({ title: 'Set module parameters', summary: 'motor.max_speed = 80, motor.protocol = "servo"' });
    expect(params!.plain).toBe('Motor › Maximum speed = 80 %, Motor › Protocol = Servo');
    expect(removed!.plain).toBe('Brush');
  });

  it('refuses incompatible ports with a clear error', async () => {
    await expect(run('graph.connect', { from: 'trig.down', to: 'leds.color' })).rejects.toMatchObject({ code: 'bad_args' });
  });

  it('rejects malformed input before running', async () => {
    await expect(getRegistry().execute('graph.connect', { from: 'nope', to: 1 })).rejects.toMatchObject({ code: 'bad_args' });
  });

  it('undoes and redoes edits', async () => {
    await run('graph.remove_nodes', { nodes: ['brush'] });
    expect(getState().graph.canUndo).toBe(true);
    await run('graph.undo', {});
    expect(getState().graph.doc.nodes.some((n) => n.id === 'brush')).toBe(true);
    await run('graph.redo', {});
    expect(getState().graph.doc.nodes.some((n) => n.id === 'brush')).toBe(false);
  });

  it('changes Settings tab values', async () => {
    await run('settings.set', { values: { 'motor.max_speed': 70 } });
    expect(getState().graph.doc.nodes.find((n) => n.id === 'motor')!.params).toEqual({ max_speed: 70 });
    await expect(run('settings.set', { values: { 'motor.max_speed': 170 } })).rejects.toMatchObject({ code: 'bad_args' });
  });

  it('turns the device menu off and on again', async () => {
    await run('graph.set_menu', { on: false });
    expect(getState().graph.doc.menu).toBe(false);
    await run('graph.set_menu', { on: true });
    expect('menu' in getState().graph.doc).toBe(false);  // the default: on, on the first display
    await expect(run('graph.set_menu', { on: true, display: 'motor' })).rejects.toMatchObject({ code: 'bad_args' });
    await expect(run('graph.set_menu', { on: true, display: 'ghost' })).rejects.toMatchObject({ code: 'not_found' });
  });

  it('refuses device commands while disconnected', async () => {
    await expect(run('device.status', {})).rejects.toMatchObject({ code: 'disconnected' });
  });

  it('switches tabs for AI edits when Follow AI is on', async () => {
    await run('graph.set_params', { node: 'motor', params: { max_speed: 60 } }, 'ai');
    expect(getState().ui.tab).toBe('configuration');
  });

  it('marks the modules an AI changed, and only those', async () => {
    await run('graph.set_params', { node: 'motor', params: { max_speed: 60 } }, 'ai');
    expect(getState().ui.aiChanged?.ids).toEqual(['motor']);
    const added = await run('graph.add_node', { type: 'map_range' }, 'ai');
    await run('graph.connect', { from: 'speed.value', to: `${added.id}.in` }, 'ai');
    expect(getState().ui.aiChanged?.ids.sort()).toEqual([added.id, 'speed'].sort());
    await run('graph.set_params', { node: 'motor', params: { max_speed: 50 } });
    expect(getState().ui.aiChanged?.ids.sort()).toEqual([added.id, 'speed'].sort());
  });
});

describe('MCP manifest', () => {
  it('describes every exposed command with a JSON Schema', () => {
    const tools = getRegistry().manifest();
    const names = tools.map((t) => t.name);
    expect(names).toEqual(expect.arrayContaining(['graph_connect', 'configs_save', 'drivers_validate', 'live_watch', 'app_status']));
    expect(names).not.toContain('graph_move_nodes');
    expect(names).toContain('graph_send');
    expect(names).not.toContain('graph_reconnect');
    expect(getRegistry().commandForTool('live_button_down')).toBeNull();
    for (const tool of tools) expect(tool.inputSchema.type).toBe('object');
    expect(getRegistry().commandForTool('graph_add_node')).toBe('graph.add_node');
  });
});

describe('connecting', () => {
  it('runs the handshake and loads the running graph', async () => {
    const device = new FakeDevice(fakeFirmware());
    setProviders([{ id: 'usb', availability: () => ({ ok: true }), pick: async () => device }]);
    const result = await run('connection.connect', { transport: 'usb' });
    expect(result).toMatchObject({ connected: true, device: 'Caznic-TEST' });
    const state = getState();
    expect(state.connection.status).toBe('ready');
    expect(state.catalog.index.size).toBe(FIXTURE_DESCRIPTORS.length);
    expect(state.graph.doc.id).toBe('default');
    expect(state.configs.active).toBe('default');
    expect(device.requests.map((r) => r.cmd)).toEqual(expect.arrayContaining(['hello', 'catalog.get', 'cfg.list', 'graph.get', 'sub.set']));
  });

  it('applies the working graph with cfg.write', async () => {
    const device = new FakeDevice(fakeFirmware());
    setProviders([{ id: 'usb', availability: () => ({ ok: true }), pick: async () => device }]);
    await run('connection.connect', { transport: 'usb' });
    await run('graph.set_params', { node: 'motor', params: { max_speed: 55 } });
    await run('configs.save', {});
    const write = device.requests.find((r) => r.cmd === 'cfg.write')!;
    expect(write.args.activate).toBe(true);
    expect(JSON.parse(device.uploaded(write.args.x)).nodes.find((n: { id: string }) => n.id === 'motor').params).toEqual({ max_speed: 55 });
  });
});

describe('things happening at the same time', () => {
  it('cancels a connection attempt that hangs in the handshake', async () => {
    const device = new FakeDevice(fakeFirmware());
    device.answering = false;
    setProviders([{ id: 'usb', availability: () => ({ ok: true }), pick: async () => device }]);
    const connecting = run('connection.connect', { transport: 'usb' }).catch((e: { code: string }) => e.code);
    await until(() => getState().connection.step === 'Handshake');
    await run('connection.cancel', {});
    expect(await connecting).toBe('cancelled');
    expect(getState().connection).toMatchObject({ status: 'idle', error: null });
  });

  it('sends STOP at once while a long button press runs, and ends the press', async () => {
    const device = await connectFake();
    const started = Date.now();
    const press = run('live.press_button', { button: 'trig', duration_ms: 10_000 }, 'ai');
    await until(() => device.requests.some((r) => r.cmd === 'input.button'));
    await run('device.stop', {});
    expect(device.requests.map((r) => r.cmd)).toContain('safety.stop');
    await press;
    expect(Date.now() - started).toBeLessThan(2000);
    expect(device.requests.filter((r) => r.cmd === 'input.button').at(-1)!.args.down).toBe(false);
  });

  it('drops a preview that has not gone out when Revert comes first', async () => {
    const device = await connectFake();
    await run('graph.add_node', { type: 'map_range' });
    await run('configs.revert', {});
    await new Promise((r) => setTimeout(r, 250));
    expect(device.requests.map((r) => r.cmd)).not.toContain('graph.load');
  });

  it('lets a preview upload under way finish before Revert', async () => {
    const device = await connectFake();
    slowDown(device);
    await run('graph.add_node', { type: 'map_range' });
    await until(() => device.requests.some((r) => r.cmd === 'xfer.put'));
    await run('configs.revert', {});
    const cmds = device.requests.map((r) => r.cmd);
    expect(cmds.indexOf('graph.load')).toBeGreaterThan(-1);
    expect(cmds.indexOf('graph.load')).toBeLessThan(cmds.indexOf('cfg.revert'));
  });

  it('does not download the graph again for its own change', async () => {
    const device = await connectFake();
    device.overrides.set('graph.param', () => {
      device.emit({ t: 'evt', k: 'graph.changed', g: 2 });
      return { g: 2 };
    });
    await run('graph.set_params', { node: 'motor', params: { max_speed: 55 } });
    await until(() => getState().graph.generation === 2);
    await new Promise((r) => setTimeout(r, 20));
    expect(device.requests.filter((r) => r.cmd === 'graph.get')).toHaveLength(1);
  });

  it('becomes view-only when another app takes control, and takes it back', async () => {
    const device = await connectFake();
    device.emit({ t: 'evt', k: 'session' });
    await until(() => getState().device.hello?.control === false);
    await expect(run('configs.save', {})).rejects.toMatchObject({ code: 'busy' });
    await run('connection.take_control', {});
    expect(getState().device.hello?.control).toBe(true);
  });

  it('keeps unsaved edits across a reconnect and sends them on request', async () => {
    const device = await connectFake();
    await run('graph.set_params', { node: 'motor', params: { max_speed: 55 } });
    device.drop();
    await until(() => getState().connection.status === 'reconnecting');
    await until(() => getState().connection.status === 'ready', 3000);
    const motor = () => getState().graph.doc.nodes.find((n) => n.id === 'motor')!;
    expect(motor().params).toEqual({ max_speed: 55 });
    expect(getState().graph.behind).toBe(true);
    await run('graph.send', {});
    expect(getState().graph.behind).toBe(false);
    expect(device.requests.map((r) => r.cmd)).toContain('graph.load');
  });

  it('marks the device as behind while the graph has errors, then catches up', async () => {
    const device = await connectFake();
    const motorType = getState().graph.doc.nodes.find((n) => n.id === 'motor')!.type;
    const second = await run('graph.add_node', { type: motorType });
    await until(() => getState().graph.behind);
    // While behind, a parameter change is not sent on its own: the device lacks the edits before it.
    await run('graph.set_params', { node: 'motor', params: { max_speed: 40 } });
    await new Promise((r) => setTimeout(r, 250));
    expect(device.requests.map((r) => r.cmd)).not.toContain('graph.param');
    await run('graph.remove_nodes', { nodes: [second.id] });
    await until(() => !getState().graph.behind && device.requests.some((r) => r.cmd === 'graph.load'));
    // The reload carries the parameter change made while the device was behind.
    const load = device.requests.filter((r) => r.cmd === 'graph.load').at(-1)!;
    const sent = JSON.parse(device.uploaded(load.args.x)) as { nodes: { id: string; params?: object }[] };
    expect(sent.nodes.find((n) => n.id === 'motor')!.params).toEqual({ max_speed: 40 });
  });
});

async function connectFake(): Promise<FakeDevice> {
  const device = new FakeDevice(fakeFirmware());
  setProviders([{ id: 'usb', availability: () => ({ ok: true }), pick: async () => device }]);
  await run('connection.connect', { transport: 'usb' });
  return device;
}

/** Makes every line take a few milliseconds on the way to the device, like a real link. */
function slowDown(device: FakeDevice): void {
  const write = device.write.bind(device);
  device.write = async (bytes) => {
    await new Promise((r) => setTimeout(r, 5));
    return write(bytes);
  };
}

async function until(condition: () => boolean, timeoutMs = 1000): Promise<void> {
  const deadline = Date.now() + timeoutMs;
  while (!condition()) {
    if (Date.now() > deadline) throw new Error('condition not met in time');
    await new Promise((r) => setTimeout(r, 5));
  }
}

/** Just enough firmware to connect: answers the handshake from the fixture catalog and the default configuration. */
function fakeFirmware(): Handler {
  const config = JSON.stringify(defaultConfig());
  return (cmd, _args, device) => {
    switch (cmd) {
      case 'hello':
        return { proto: 1, fw: '0.1.0', board: 'main-pcb-v2', name: 'Caznic-TEST', catalog_hash: 'h1', control: true };
      case 'catalog.get':
        return device.stage(JSON.stringify(FIXTURE_DESCRIPTORS));
      case 'drv.list':
        return [];
      case 'cfg.list':
        return { active: 'default', items: [{ id: 'default', name: 'Default', builtin: true }] };
      case 'graph.get':
        return { ...device.stage(config), g: 1, preview: false };
      case 'sys.get':
        return { name: 'Caznic-TEST', protect: { current_a: 20, cells: 'auto', cell_min_v: 3, ntc_max_c: 80 }, power: { sleep_after_min: 10 }, ble: { mode: 'always' } };
      case 'sub.set':
        return { g: 1, map: ['speed.value', 'motor.rpm'] };
      case 'graph.status':
        return { g: 1, nodes: [] };
      case 'graph.load':
      case 'cfg.write':
        return { g: 2, problems: [] };
      default:
        return {};
    }
  };
}
