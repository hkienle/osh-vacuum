import { afterEach, describe, expect, it } from 'vitest';
import { DeviceClient } from './client';
import { downloadBytes, uploadBytes, uploadText } from './transfer';
import { sha256Hex } from './package';
import { FakeDevice } from '../test/fake-device';
import { crc32Hex } from '../protocol/codec';

/** 300 bytes: five chunks of the fake device's 64. */
const MODULE = Uint8Array.from({ length: 300 }, (_, i) => (i * 7) & 0xff);

let client: DeviceClient | null = null;

afterEach(async () => {
  await client?.close();
  client = null;
});

async function connect(device: FakeDevice): Promise<DeviceClient> {
  await device.open();
  client = new DeviceClient(device);
  client.start();
  return client;
}

/** A device whose drv.check accepts any package (the fake consumes the module itself). */
const checking = () => new FakeDevice((cmd) => (cmd === 'drv.check' ? { ok: true } : {}));

const cmds = (device: FakeDevice) => device.requests.map((r) => r.cmd);

describe('uploading bytes', () => {
  it('sends a module in chunks, binary-safe, and names its SHA-256', async () => {
    const device = checking();
    const c = await connect(device);
    const sha256 = await sha256Hex(MODULE);
    const { x, skipped } = await uploadBytes(c, MODULE, { sha256 });
    expect(skipped).toBe(false);
    expect(device.requests[0]).toEqual({ cmd: 'xfer.put', args: { size: 300, crc: crc32Hex(MODULE), sha256 } });
    expect(cmds(device).filter((cmd) => cmd === 'xfer.data')).toHaveLength(5);
    expect(Array.from(device.uploadedBytes(x))).toEqual(Array.from(MODULE));
  });

  it('skips the upload when the device has the module already (have)', async () => {
    const device = checking();
    const c = await connect(device);
    const sha256 = await sha256Hex(MODULE);
    const first = await uploadBytes(c, MODULE, { sha256 });
    await c.request('drv.check', { x: await uploadText(c, '{"id":"demo"}'), wasm: first.x });
    expect(device.ramCache?.sha256).toBe(sha256);

    const before = device.requests.length;
    const second = await uploadBytes(c, MODULE, { sha256 });
    expect(second.skipped).toBe(true);
    expect(cmds(device).slice(before)).toEqual(['xfer.put']);  // no xfer.data at all
    expect(Array.from(device.uploadedBytes(second.x))).toEqual(Array.from(MODULE));
  });

  it('uploads again when size, CRC or hash differ, and never skips without a hash', async () => {
    const device = checking();
    const c = await connect(device);
    const sha256 = await sha256Hex(MODULE);
    await c.request('drv.check', { x: await uploadText(c, '{}'), wasm: (await uploadBytes(c, MODULE, { sha256 })).x });
    const changed = MODULE.slice();
    changed[0] = changed[0]! ^ 1;
    expect((await uploadBytes(c, changed, { sha256: await sha256Hex(changed) })).skipped).toBe(false);
    expect((await uploadBytes(c, MODULE)).skipped).toBe(false);
  });

  it('frees the slot when an upload fails half-way', async () => {
    const device = checking();
    const c = await connect(device);
    device.overrides.set('xfer.data', (args, builtIn) => {
      if (Number(args.o) >= 128) throw new Error('flash full');
      return builtIn();
    });
    await expect(uploadBytes(c, MODULE)).rejects.toMatchObject({ code: 'internal' });
    await new Promise((r) => setTimeout(r, 10));
    expect(cmds(device)).toContain('xfer.drop');
  });
});

describe('downloading bytes', () => {
  it('reads a staged module back, checked by size and CRC', async () => {
    const device = checking();
    const c = await connect(device);
    const { x } = await uploadBytes(c, MODULE);
    const bytes = await downloadBytes(c, { x, size: MODULE.length, crc: crc32Hex(MODULE) });
    expect(Array.from(bytes)).toEqual(Array.from(MODULE));
    await expect(downloadBytes(c, { x, size: MODULE.length, crc: '00000000' })).rejects.toMatchObject({ code: 'crc' });
  });
});
