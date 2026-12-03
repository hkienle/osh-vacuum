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

  it('refuses device commands while disconnected', async () => {
    await expect(run('device.status', {})).rejects.toMatchObject({ code: 'disconnected' });
  });

  it('switches tabs for AI edits when Follow AI is on', async () => {
    await run('graph.set_params', { node: 'motor', params: { max_speed: 60 } }, 'ai');
    expect(getState().ui.tab).toBe('configuration');
  });
});

describe('MCP manifest', () => {
  it('describes every exposed command with a JSON Schema', () => {
    const tools = getRegistry().manifest();
    const names = tools.map((t) => t.name);
    expect(names).toEqual(expect.arrayContaining(['graph_connect', 'configs_save', 'drivers_validate', 'live_watch', 'app_status']));
    expect(names).not.toContain('graph_move_nodes');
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
