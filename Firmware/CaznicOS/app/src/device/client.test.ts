import { afterEach, describe, expect, it, vi } from 'vitest';
import { DeviceClient } from './client';
import { downloadText, uploadText } from './transfer';
import { DeviceErrorReply, FakeDevice, NO_REPLY } from '../test/fake-device';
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
    await new Promise((r) => setTimeout(r, 0));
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

  it('writes one line at a time, even to a slow transport', async () => {
    const { device, client } = connect((cmd) => ({ cmd }));
    let writing = 0;
    let overlapped = false;
    const write = device.write.bind(device);
    device.write = async (bytes) => {
      overlapped ||= writing > 0;
      writing++;
      await new Promise((r) => setTimeout(r, 2));
      writing--;
      return write(bytes);
    };
    const answers = await Promise.all(['a', 'b', 'c'].map((cmd) => client.request(cmd)));
    expect(answers).toEqual([{ cmd: 'a' }, { cmd: 'b' }, { cmd: 'c' }]);
    expect(overlapped).toBe(false);
  });

  it('gives up on a device that answers no ping at all', async () => {
    vi.useFakeTimers();
    const { device, client } = connect(() => ({}), { heartbeatMs: 200, maxSilentPings: 2 });
    let reason: string | undefined;
    client.on('close', (r) => (reason = r));
    device.answering = false;
    await vi.advanceTimersByTimeAsync(5000);
    expect(client.isClosed).toBe(false);
    await vi.advanceTimersByTimeAsync(3000);
    expect(client.isClosed).toBe(true);
    expect(reason).toBe('The device stopped answering');
  });

  it('keeps pinging while an answer is overdue, without giving up on a busy device', async () => {
    vi.useFakeTimers();
    const { device, client } = connect(() => ({}), { heartbeatMs: 200, maxSilentPings: 2 });
    device.answering = false;
    const slow = client.request('drv.test', {}, { timeoutMs: 20_000 }).catch((e: AppError) => e.code);
    await vi.advanceTimersByTimeAsync(10_000);
    expect(device.requests.filter((r) => r.cmd === 'ping').length).toBeGreaterThanOrEqual(3);
    expect(client.isClosed).toBe(false);  // the pings went unanswered while drv.test was still running
    await vi.advanceTimersByTimeAsync(11_000);
    expect(await slow).toBe('timeout');
    await client.close();
  });

  it('keeps a quiet link that still sends telemetry', async () => {
    vi.useFakeTimers();
    const { device, client } = connect(() => ({}), { heartbeatMs: 200, maxSilentPings: 2 });
    device.answering = false;
    for (let i = 0; i < 20; i++) {
      device.emit({ t: 'sys', ms: i });
      await vi.advanceTimersByTimeAsync(500);
    }
    expect(client.isClosed).toBe(false);
    await client.close();
  });

  it('refuses a line longer than the device accepts without sending anything', async () => {
    const { device, client } = connect(() => ({}));
    const error = await client.request('graph.param', { value: 'x'.repeat(5000) }).catch((e: AppError) => e);
    expect(error).toMatchObject({ code: 'too_large' });
    expect(device.requests).toHaveLength(0);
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

  it('stops a download that does not move forward', async () => {
    const { device, client } = connect(() => ({}));
    device.overrides.set('xfer.read', () => ({ d: '', o: 0, done: false }));
    await expect(downloadText(client, device.stage('{"a":1}'))).rejects.toMatchObject({ code: 'protocol' });
  });

  it('stops a download that grows past the announced size', async () => {
    const { device, client } = connect(() => ({}));
    const handle = { ...device.stage('{"a":1,"b":2}'), size: 4 };
    await expect(downloadText(client, handle)).rejects.toMatchObject({ code: 'protocol' });
  });

  it('counts a chunk as sent when only its answer got lost', async () => {
    const { device, client } = connect(() => ({}), { timeoutMs: 30 });
    let lost = false;
    device.overrides.set('xfer.data', (_args, builtIn) => {
      const answer = builtIn();
      if (lost) return answer;
      lost = true;
      return NO_REPLY;
    });
    const text = 'z'.repeat(150);
    const x = await uploadText(client, text);
    expect(device.uploaded(x)).toBe(text);
  });

  it('frees the slot of an upload that failed half way', async () => {
    const { device, client } = connect(() => ({}));
    device.overrides.set('xfer.data', () => {
      throw new DeviceErrorReply('too_large', 'past the announced size');
    });
    await expect(uploadText(client, 'z'.repeat(150))).rejects.toMatchObject({ code: 'too_large' });
    await new Promise((r) => setTimeout(r, 0));
    expect(device.requests.map((r) => r.cmd)).toContain('xfer.drop');
  });

  it('rejects a damaged download', async () => {
    const { device, client } = connect(() => ({}));
    const handle = { ...device.stage('{"a":1}'), crc: '00000000' };
    await expect(downloadText(client, handle)).rejects.toMatchObject({ code: 'crc' });
  });
});
