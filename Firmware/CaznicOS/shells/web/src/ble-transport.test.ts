import { describe, expect, it, vi } from 'vitest';
import { bleProvider } from './ble-transport';
import { FakeBleDevice, bytes, stubBrowser, text } from './test/browser-fakes';

const NUS_SERVICE = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';

async function connected() {
  const device = new FakeBleDevice();
  const bluetooth = { requestDevice: vi.fn(async () => device) };
  stubBrowser({ bluetooth });
  const transport = (await bleProvider().pick())!;
  const received: Uint8Array[] = [];
  const closed = vi.fn();
  transport.onData((b) => received.push(b));
  transport.onClose(closed);
  await transport.open();
  return { device, bluetooth, transport, received, closed };
}

describe('Bluetooth transport', () => {
  it('explains why it is unavailable', () => {
    stubBrowser({});
    expect(bleProvider().availability()).toMatchObject({ ok: false, reason: expect.stringMatching(/Web Bluetooth/) });
    stubBrowser({ bluetooth: {} }, false);
    expect(bleProvider().availability()).toEqual({ ok: false, reason: 'Needs HTTPS' });
  });

  it('asks for Caznic devices with the UART service, and returns null when the chooser is closed', async () => {
    const { bluetooth, transport } = await connected();
    expect(transport.info).toEqual({ kind: 'ble', label: 'Caznic-1234' });
    expect(bluetooth.requestDevice).toHaveBeenCalledWith({ filters: [{ namePrefix: 'Caznic' }], optionalServices: [NUS_SERVICE] });

    stubBrowser({ bluetooth: { requestDevice: vi.fn(async () => Promise.reject(new DOMException('cancelled', 'NotFoundError'))) } });
    expect(await bleProvider().pick()).toBeNull();
  });

  it('gives up on a device that does not answer, and aborts the pending connect', async () => {
    vi.useFakeTimers();
    try {
      const device = new FakeBleDevice();
      device.gatt.connect.mockImplementation(() => new Promise(() => undefined));
      stubBrowser({ bluetooth: { requestDevice: vi.fn(async () => device) } });
      const transport = (await bleProvider().pick())!;
      const closed = vi.fn();
      transport.onClose(closed);
      const opening = expect(transport.open()).rejects.toThrow('did not answer');
      await vi.advanceTimersByTimeAsync(10_000);
      await opening;
      expect(device.gatt.disconnect).toHaveBeenCalled();
      expect(closed).not.toHaveBeenCalled();
    } finally {
      vi.useRealTimers();
    }
  });

  it('passes notifications on as bytes', async () => {
    const { device, received } = await connected();
    expect(device.tx.startNotifications).toHaveBeenCalled();
    device.tx.notify(bytes('{"t":"val"'));
    device.tx.notify(bytes(',"g":1}\n'));
    expect(text(received)).toBe('{"t":"val","g":1}\n');
  });

  it('writes long lines in pieces of 240 bytes and never interleaves two lines', async () => {
    const { device, transport } = await connected();
    const long = 'a'.repeat(500) + '\n';
    await Promise.all([transport.write(bytes(long)), transport.write(bytes('b\n'))]);
    expect(device.rx.writes.map((w) => w.length)).toEqual([240, 240, 21, 2]);
    expect(text(device.rx.writes)).toBe(long + 'b\n');
  });

  it('reports a lost link', async () => {
    const { device, closed } = await connected();
    device.drop();
    expect(closed).toHaveBeenCalledWith('Bluetooth connection lost');
  });

  it('reports a requested close once', async () => {
    const { device, transport, closed } = await connected();
    await transport.close();
    expect(device.gatt.disconnect).toHaveBeenCalled();
    expect(closed).toHaveBeenCalledTimes(1);
    expect(closed).toHaveBeenCalledWith('closed');
  });
});
