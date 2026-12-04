import { describe, expect, it, vi } from 'vitest';
import { serialProvider } from './serial-transport';
import { FakeSerialPort, bytes, fakeSerial, settle, stubBrowser, text } from './test/browser-fakes';

async function connected() {
  const port = new FakeSerialPort();
  const serial = fakeSerial([port], port);
  stubBrowser({ serial });
  const transport = (await serialProvider().pick())!;
  const received: Uint8Array[] = [];
  const closed = vi.fn();
  transport.onData((b) => received.push(b));
  transport.onClose(closed);
  await transport.open();
  return { port, serial, transport, received, closed };
}

describe('serial transport', () => {
  it('explains why it is unavailable', () => {
    stubBrowser({});
    expect(serialProvider().availability()).toMatchObject({ ok: false, reason: expect.stringMatching(/Web Serial/) });
    stubBrowser({ serial: fakeSerial([], null) }, false);
    expect(serialProvider().availability()).toEqual({ ok: false, reason: 'Needs HTTPS' });
    stubBrowser({ serial: fakeSerial([], null) });
    expect(serialProvider().availability()).toEqual({ ok: true });
  });

  it('asks the chooser for Espressif ports only, and returns null when it is closed', async () => {
    const serial = fakeSerial([], null);
    stubBrowser({ serial });
    expect(await serialProvider().pick()).toBeNull();
    expect(serial.requestPort).toHaveBeenCalledWith({ filters: [{ usbVendorId: 0x303a }] });
  });

  it('releases DTR and RTS together on open, so the chip does not reset', async () => {
    const { port } = await connected();
    expect(port.signals).toEqual([{ dataTerminalReady: false, requestToSend: false }]);
  });

  it('moves bytes both ways', async () => {
    const { port, transport, received } = await connected();
    port.push(bytes('{"t":"sys"}\n'));
    await settle();
    expect(text(received)).toBe('{"t":"sys"}\n');
    await transport.write(bytes('{"req":1,"cmd":"hello"}\n'));
    expect(text(port.written)).toBe('{"req":1,"cmd":"hello"}\n');
  });

  it('queues overlapping writes instead of failing on the locked stream', async () => {
    const { port, transport } = await connected();
    port.writable = new WritableStream({
      write: async (chunk) => {
        await new Promise((resolve) => setTimeout(resolve, 5));
        port.written.push(chunk);
      },
    });
    await Promise.all([transport.write(bytes('first\n')), transport.write(bytes('second\n'))]);
    expect(text(port.written)).toBe('first\nsecond\n');
  });

  it('reports an unplugged cable, but not another port being unplugged', async () => {
    const { serial, port, closed } = await connected();
    serial.unplug(new FakeSerialPort());
    expect(closed).not.toHaveBeenCalled();
    serial.unplug(port);
    expect(closed).toHaveBeenCalledWith('The USB cable was unplugged');
  });

  it('reports a requested close once', async () => {
    const { transport, closed } = await connected();
    await transport.close();
    await settle();
    expect(closed).toHaveBeenCalledTimes(1);
    expect(closed).toHaveBeenCalledWith('closed');
  });

  it('reconnects to the port a reset board came back as', async () => {
    const { serial, port, transport } = await connected();
    serial.unplug(port);
    await transport.close();
    const again = new FakeSerialPort();
    serial.granted.splice(0, serial.granted.length, again);
    await transport.open();
    expect(again.readable).not.toBeNull();
    await transport.write(bytes('ping\n'));
    expect(text(again.written)).toBe('ping\n');
  });

  it('lists ports allowed before and reopens one without the chooser', async () => {
    const board = new FakeSerialPort();
    const other = new FakeSerialPort({ usbVendorId: 0x2341, usbProductId: 0x0043 });
    const serial = fakeSerial([other, board], null);
    stubBrowser({ serial });
    const provider = serialProvider();
    const listed = await provider.list!();
    expect(listed).toHaveLength(1);
    const transport = await provider.pick(listed[0]);
    expect(transport).not.toBeNull();
    expect(serial.requestPort).not.toHaveBeenCalled();
  });
});
