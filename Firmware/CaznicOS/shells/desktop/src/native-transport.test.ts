import { beforeEach, describe, expect, it, vi } from 'vitest';
import { FakeChannel, coreModule, tauri } from './test/tauri-fakes';

vi.mock('@tauri-apps/api/core', () => coreModule());
const { nativeProvider } = await import('./native-transport');

const BOARD = { id: '/dev/cu.usbmodem1101', label: 'ESP32-S3', detail: '/dev/cu.usbmodem1101' };

beforeEach(() => {
  tauri.reset();
  tauri.handlers.set('transport_list', () => [BOARD]);
  tauri.handlers.set('transport_open', () => undefined);
  tauri.handlers.set('transport_write', () => undefined);
  tauri.handlers.set('transport_close', () => undefined);
});

async function opened() {
  const transport = (await nativeProvider('usb').pick(BOARD))!;
  const received: Uint8Array[] = [];
  const closed = vi.fn();
  transport.onData((bytes) => received.push(bytes));
  transport.onClose(closed);
  await transport.open();
  const { onData, onClose } = tauri.argsOf<{ onData: FakeChannel<ArrayBuffer>; onClose: FakeChannel<string> }>('transport_open');
  return { transport, received, closed, onData, onClose };
}

describe('native transport', () => {
  it('lists devices through the Rust side', async () => {
    expect(await nativeProvider('ble').list!()).toEqual([BOARD]);
    expect(tauri.argsOf('transport_list')).toEqual({ kind: 'ble' });
  });

  it('opens the hinted device and passes bytes both ways', async () => {
    const { transport, received, onData } = await opened();
    expect(tauri.argsOf('transport_open')).toMatchObject({ kind: 'usb', id: BOARD.id });
    expect(transport.info).toEqual({ kind: 'usb', label: 'USB' });

    onData.onmessage(new TextEncoder().encode('{"t":"sys"}\n').buffer);
    expect(new TextDecoder().decode(received[0])).toBe('{"t":"sys"}\n');

    const line = new TextEncoder().encode('{"req":1,"cmd":"hello"}\n');
    await transport.write(line);
    expect(tauri.argsOf<Uint8Array>('transport_write')).toBe(line);
  });

  it('reports the end of the link with the reason from Rust', async () => {
    const { closed, onClose } = await opened();
    onClose.onmessage('The USB cable was unplugged');
    expect(closed).toHaveBeenCalledWith('The USB cable was unplugged');
  });

  it('uses the only device when none was chosen, and explains otherwise', async () => {
    expect((await nativeProvider('usb').pick())?.info.label).toBe('USB');
    tauri.handlers.set('transport_list', () => []);
    await expect(nativeProvider('usb').pick()).rejects.toThrow(/No board found/);
    tauri.handlers.set('transport_list', () => [BOARD, { ...BOARD, id: 'COM4' }]);
    await expect(nativeProvider('usb').pick()).rejects.toThrow(/Several devices/);
  });

  it('names a Bluetooth link after the device', async () => {
    const transport = await nativeProvider('ble').pick({ id: 'uuid-1', label: 'Caznic-1234', rssi: -60 });
    expect(transport?.info).toEqual({ kind: 'ble', label: 'Caznic-1234' });
  });

  it('turns a Rust error string into an Error', async () => {
    tauri.handlers.set('transport_open', () => {
      throw 'Could not open /dev/cu.usbmodem1101: busy';
    });
    const transport = (await nativeProvider('usb').pick(BOARD))!;
    await expect(transport.open()).rejects.toThrow('Could not open /dev/cu.usbmodem1101: busy');
  });
});
