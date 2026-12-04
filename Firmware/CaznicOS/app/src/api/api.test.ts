import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { z } from 'zod';
import { getRegistry, initApi, run } from './index';
import { history } from './edit';
import { getState, initialState, patch, useStore } from '../state/store';
import { setProviders } from '../device/transports';
import { getSession } from '../device/session';
import { FakeDevice, type Handler } from '../test/fake-device';
import { FIXTURE_DESCRIPTORS, defaultConfig, fixtureCatalog } from '../test/catalog-fixture';
import { readBundle, sha256Hex, writeBundle } from '../device/package';
import { CatalogIndex } from '../model/catalog';
import { paletteSections } from '../ui/editor/Palette';
import { useConfirm } from '../state/confirm';
import type { DriverBuild, PackageFiles, Platform } from '../platform';
import type { NodeTypeDescriptor } from '../protocol/messages';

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
  return (cmd, args, device) => {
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
      // Code packages (M23): the fake device consumes the module itself (test/fake-device.ts) and answers like this.
      case 'drv.check':
        return { ok: true, tests: [{ name: 'counts', pass: true }], code: { bytes: 8, sha256: '', exports: ['drv_init', 'drv_poll'], use: { drv_poll: { insns: 1200, host_ms: 0 } } } };
      case 'drv.test':
        return { init: { ok: true }, polls: [{ outputs: { count: 1 } }, { outputs: { count: 2 } }], trace: [], code: { backend: 'wasm', use: {}, log: ['started'], log_dropped: 0 } };
      case 'drv.install': {
        const manifest = JSON.parse(device.uploaded(args.x)) as { id: string; version: string };
        return { id: manifest.id, version: manifest.version };
      }
      default:
        return {};
    }
  };
}

// ---------------------------------------------------------------------------------------------------------------------
// Custom blocks (code packages, M23)

const WASM = new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
const SOURCE = { 'src/demo_counter.c': 'int drv_init(void) { return 0; }\n' };

/** demo_counter's manifest naming the hash of `wasm` (as a build leaves it). */
async function counterManifest(wasm = WASM): Promise<string> {
  const manifest = {
    driver: 1,
    id: 'demo_counter',
    version: '1.0.0',
    name: 'Demo counter',
    bus: 'none',
    category: 'logic',
    period_ms: 20,
    code: { abi: 1, wasm_sha256: await sha256Hex(wasm) },
    tests: [{ name: 'counts', steps: [{ after_ms: 20 }] }],
  };
  return JSON.stringify(manifest, null, 2);
}

async function counterBundle(): Promise<string> {
  return writeBundle({ manifest: await counterManifest(), files: SOURCE, wasm: WASM });
}

/** A desktop build hook that compiles nothing: it hands back WASM and the manifest with its hash. */
function fakeBuild(calls: PackageFiles[] = []): (files: PackageFiles) => Promise<DriverBuild> {
  return async (files) => {
    calls.push(files);
    if (files['src/demo_counter.c']?.includes('syntax error')) {
      const diagnostics = [{ file: 'src/demo_counter.c', line: 1, col: 1, severity: 'error' as const, msg: 'expected expression' }];
      return { ok: false, manifest: files['driver.json']!, portsHeader: '', diagnostics, log: 'src/demo_counter.c:1:1: error: expected expression', ms: 5 };
    }
    return { ok: true, manifest: await counterManifest(), portsHeader: '// cz_ports.h\n', wasm: WASM, sha256: await sha256Hex(WASM), diagnostics: [], log: '', ms: 12 };
  };
}

describe('custom blocks (code packages)', () => {
  /** Questions the app asked, answered yes. */
  const asked: { title: string; body: string }[] = [];
  let stop: () => void;
  beforeEach(() => {
    asked.length = 0;
    stop = useConfirm.subscribe(({ pending }) => {
      if (!pending) return;
      asked.push({ title: pending.title, body: pending.body });
      pending.resolve(true);
    });
  });
  afterEach(() => {
    stop();
    delete platform.buildDriver;
  });

  it('lists custom blocks in the palette under "Custom blocks", right after Logic', () => {
    const counter: NodeTypeDescriptor = {
      type: 'drv:demo_counter',
      rev: 1,
      name: 'Demo counter',
      category: 'custom',
      summary: 'Counts',
      source: 'driver',
      driver: { id: 'demo_counter', version: '1.0.0', kind: 'logic', code: { abi: 1, backend: 'wasm', bytes: 8, sha256: 'ab'.repeat(32), period_ms: 20 } },
      inputs: [],
      outputs: [],
      params: [],
      resources: [],
    };
    const sections = paletteSections(new CatalogIndex([...FIXTURE_DESCRIPTORS, counter]), false);
    const labels = sections.map((section) => section.label);
    expect(labels.indexOf('Custom blocks')).toBe(labels.indexOf('Logic') + 1);
    expect(sections.find((section) => section.id === 'custom')?.types.map((d) => d.type)).toEqual(['drv:demo_counter']);
    expect(paletteSections(fixtureCatalog(), false).map((section) => section.label)).not.toContain('Custom blocks');
  });

  it('refuses to build without the desktop app', async () => {
    await expect(run('drivers.build', { files: { 'driver.json': await counterManifest(), ...SOURCE } })).rejects.toMatchObject({
      code: 'unsupported',
      message: 'Building needs the desktop app or `caznic-tool driver build`',
    });
  });

  it('builds with the desktop hook, keeps the bundle in the library and never returns the module', async () => {
    const calls: PackageFiles[] = [];
    platform.buildDriver = fakeBuild(calls);
    const files = { 'driver.json': await counterManifest(new Uint8Array([9])), ...SOURCE };
    const result = await run('drivers.build', { files });
    expect(result).toEqual({ ok: true, id: 'demo_counter', bytes: 8, sha256: await sha256Hex(WASM), diagnostics: [], ms: 12 });
    expect(calls).toEqual([files]);

    const stored = await readBundle((prefs.get('drivers.library') as Record<string, string>).demo_counter!);
    expect(stored.files).toEqual({ ...SOURCE, 'src/cz_ports.h': '// cz_ports.h\n' });
    const { library } = await run('drivers.list', {});
    expect(library).toEqual([expect.objectContaining({ id: 'demo_counter', code: true, package: { bytes: 8, sha256: await sha256Hex(WASM) } })]);

    // Building again by id takes the library's files.
    await run('drivers.build', { id: 'demo_counter' });
    expect(calls[1]).toMatchObject({ 'driver.json': stored.manifest, 'src/demo_counter.c': SOURCE['src/demo_counter.c'] });
  });

  it('returns the diagnostics of a failed build and stores nothing', async () => {
    platform.buildDriver = fakeBuild();
    const result = await run('drivers.build', { files: { 'driver.json': await counterManifest(), 'src/demo_counter.c': 'syntax error' } });
    expect(result).toMatchObject({ ok: false, id: 'demo_counter', diagnostics: [{ file: 'src/demo_counter.c', line: 1, severity: 'error' }] });
    expect(result).not.toHaveProperty('wasm');
    expect(prefs.get('drivers.library')).toBeUndefined();
    await expect(run('drivers.build', { files: { 'driver.json': '{}', 'demo.wasm': '' } })).rejects.toMatchObject({ code: 'bad_args' });
  });

  it('sends a package as two handles: the manifest as x, the module as wasm, waiting 30 s', async () => {
    const device = await connectFake();
    const session = getSession()!;
    const request = vi.spyOn(session.client, 'request');
    const manifest = await counterManifest();
    await session.sendPackage('drv.check', manifest, WASM, { polls: 2 }, z.looseObject({ ok: z.boolean() }));
    const put = device.requests.find((r) => r.cmd === 'xfer.put' && r.args.sha256);
    expect(put?.args).toEqual({ size: 8, crc: expect.any(String), sha256: await sha256Hex(WASM) });
    const check = device.requests.find((r) => r.cmd === 'drv.check')!;
    expect(Object.keys(check.args).sort()).toEqual(['polls', 'wasm', 'x']);
    expect(device.uploaded(check.args.x)).toBe(manifest);
    expect(Array.from(device.uploadedBytes(check.args.wasm))).toEqual(Array.from(WASM));
    expect(request).toHaveBeenCalledWith('drv.check', expect.objectContaining({ polls: 2 }), expect.objectContaining({ timeoutMs: 30_000 }));
  });

  it('validates, tests and installs a bundle on the device, and skips the second upload', async () => {
    const device = await connectFake();
    const bundle = await counterBundle();

    expect(await run('drivers.validate', { bundle })).toMatchObject({ ok: true, code: { exports: ['drv_init', 'drv_poll'] } });

    const test = await run('drivers.test', { bundle, polls: 2, as_test_vector: true });
    expect(test).toMatchObject({ code: { backend: 'wasm', log: ['started'] }, test_vector: { steps: [{ after_ms: 40, expect: { count: [2, 0.01] } }] } });
    expect(device.requests.find((r) => r.cmd === 'drv.test')!.args).not.toHaveProperty('addr');  // code logic has no bus

    const installed = await run('drivers.install', { bundle });
    expect(installed).toMatchObject({ id: 'demo_counter', type: 'drv:demo_counter' });
    expect(asked).toEqual([
      { title: 'Install "Demo counter"?', body: 'Demo counter runs its own code. It only reads its inputs and sets its outputs, within a fixed memory and time limit per step.' },
    ]);
    expect((prefs.get('drivers.library') as Record<string, string>).demo_counter).toBe(bundle);
    expect(device.packages.get('demo_counter')?.manifest).toBe(await counterManifest());

    // Again by library id: the device holds the module, so only the manifest travels.
    const before = device.requests.length;
    await run('drivers.install', { id: 'demo_counter', force: true });
    const again = device.requests.slice(before).map((r) => `${r.cmd}${r.args.sha256 ? ' module' : ''}`);
    expect(again.slice(0, 2)).toEqual(['xfer.put module', 'xfer.put']);  // no xfer.data between: the module was skipped
    expect(device.requests.filter((r) => r.cmd === 'drv.install').at(-1)!.args).toMatchObject({ force: true });
  });

  it('takes an opened package file as json, and refuses a bare package manifest', async () => {
    await connectFake();
    expect(await run('drivers.validate', { json: await counterBundle() })).toMatchObject({ ok: true });
    await expect(run('drivers.validate', { json: await counterManifest() })).rejects.toMatchObject({ code: 'bad_args', message: expect.stringMatching(/code package/) });
    await expect(run('drivers.validate', { bundle: '{"id":"x"}' })).rejects.toMatchObject({ code: 'invalid_driver' });
    await expect(run('drivers.validate', {})).rejects.toMatchObject({ code: 'bad_args' });
  });

  it('reads a library package with its sources and exports it as <id>.czpkg', async () => {
    const bundle = await counterBundle();
    prefs.set('drivers.library', { demo_counter: bundle });
    const got = await run('drivers.get', { id: 'demo_counter' });
    expect(got).toMatchObject({ driver: { id: 'demo_counter' }, code: { sha256: await sha256Hex(WASM), bytes: 8, sources: SOURCE } });

    const saved: [string, string][] = [];
    const save = platform.files.save;
    platform.files.save = async (name, text) => void saved.push([name, text]);
    try {
      expect(await run('drivers.export', { id: 'demo_counter' })).toEqual({ file: 'demo_counter.czpkg' });
    } finally {
      platform.files.save = save;
    }
    expect(saved).toEqual([['demo_counter.czpkg', bundle]]);
  });
});
