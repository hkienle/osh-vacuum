import { afterEach, describe, expect, it, vi } from 'vitest';
import { DeviceClient } from './client';
import { downloadText, uploadText } from './transfer';
import { DeviceErrorReply, FakeDevice } from '../test/fake-device';
import { AppError } from '../protocol/errors';

function connect(handler: ConstructorParameters<typeof FakeDevice>[0], opts = {}) {
  const device = new FakeDevice(handler);
  const client = new DeviceClient(device, { heartbeatMs: 60_000, ...opts });
  client.start();
  return { device, client };
}

afterEach(() => vi.useRealTimers());

describe('DeviceClient', () => {
  it('resolves results by id', async () => {
    const { client } = connect((cmd, args) => ({ echo: cmd, args }));
    const [a, b] = await Promise.all([client.request('a', { n: 1 }), client.request('b', { n: 2 })]);
    expect(a).toEqual({ echo: 'a', args: { n: 1 } });
    expect(b).toEqual({ echo: 'b', args: { n: 2 } });
  });

  it('turns device errors into AppErrors with hints', async () => {
    const { client } = connect(() => {
      throw new DeviceErrorReply('busy', 'controlled elsewhere');
    });
    const error = await client.request('cfg.save').catch((e: unknown) => e);
    expect(error).toBeInstanceOf(AppError);
    expect((error as AppError).code).toBe('busy');
    expect((error as AppError).hint).toMatch(/Another app/);
  });

  it('times out when the device does not answer', async () => {
    vi.useFakeTimers();
    const { device, client } = connect(() => ({}), { timeoutMs: 500 });
    device.answering = false;
    const pending = client.request('graph.status').catch((e: AppError) => e.code);
    await vi.advanceTimersByTimeAsync(600);
    expect(await pending).toBe('timeout');
  });

  it('limits requests in flight', async () => {
    const { device, client } = connect(() => ({}), { maxInFlight: 2 });
    device.answering = false;
    void client.request('a').catch(() => undefined);
    void client.request('b').catch(() => undefined);
    void client.request('c').catch(() => undefined);
    await Promise.resolve();
    expect(device.requests.map((r) => r.cmd)).toEqual(['a', 'b']);
    await client.close();
  });

  it('fails pending requests when the link drops', async () => {
    const { device, client } = connect(() => ({}));
    device.answering = false;
    const pending = client.request('a').catch((e: AppError) => e.code);
    device.drop();
    expect(await pending).toBe('disconnected');
    expect(client.isClosed).toBe(true);
  });

  it('emits unsolicited frames', async () => {
    const { device, client } = connect(() => ({}));
    const frames: unknown[] = [];
    client.on('frame', (f) => frames.push(f));
    device.emit({ t: 'evt', k: 'log', msg: 'hi' });
    await new Promise((r) => setTimeout(r, 0));
    expect(frames).toEqual([{ t: 'evt', k: 'log', msg: 'hi' }]);
  });
});

describe('transfer', () => {
  it('uploads and downloads documents in chunks with CRC', async () => {
    const { device, client } = connect(() => ({}));
    const text = JSON.stringify({ note: 'ü'.repeat(200) });
    const x = await uploadText(client, text);
    expect(device.uploaded(x)).toBe(text);
    expect(await downloadText(client, device.stage(text))).toBe(text);
  });

  it('rejects a damaged download', async () => {
    const { device, client } = connect(() => ({}));
    const handle = { ...device.stage('{"a":1}'), crc: '00000000' };
    await expect(downloadText(client, handle)).rejects.toMatchObject({ code: 'crc' });
  });
});
