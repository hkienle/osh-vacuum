/**
 * USB and Bluetooth over the Rust side (PLAN §8.2): the device list is the app's own, opening needs no chooser.
 * Bytes from the device arrive on a raw IPC channel; the end of the link arrives once on a second channel.
 */
import { Channel } from '@tauri-apps/api/core';
import type { DeviceHint, Transport, TransportKind, TransportProvider } from '@caznic/app';
import { call } from './ipc';

export type NativeKind = Extract<TransportKind, 'usb' | 'ble'>;

class NativeTransport implements Transport {
  readonly info: Transport['info'];
  private receiver: ((bytes: Uint8Array) => void) | null = null;
  private closer: ((reason?: string) => void) | null = null;

  constructor(
    private readonly kind: NativeKind,
    private readonly device: DeviceHint,
  ) {
    this.info = { kind, label: kind === 'usb' ? 'USB' : device.label };
  }

  async open(): Promise<void> {
    const onData = new Channel<ArrayBuffer | number[]>();
    onData.onmessage = (message) => this.receiver?.(toBytes(message));
    const onClose = new Channel<string>();
    onClose.onmessage = (reason) => this.closer?.(reason);
    await call('transport_open', { kind: this.kind, id: this.device.id, onData, onClose });
  }

  async close(): Promise<void> {
    await call('transport_close');
  }

  async write(bytes: Uint8Array): Promise<void> {
    // A Uint8Array argument travels as the raw request body (no JSON number arrays).
    await call('transport_write', bytes);
  }

  onData(cb: (bytes: Uint8Array) => void): void {
    this.receiver = cb;
  }

  onClose(cb: (reason?: string) => void): void {
    this.closer = cb;
  }
}

/** Raw channel messages arrive as an ArrayBuffer; older Tauri versions send a number array. */
function toBytes(message: ArrayBuffer | number[]): Uint8Array {
  return message instanceof ArrayBuffer ? new Uint8Array(message) : Uint8Array.from(message);
}

export function nativeProvider(kind: NativeKind): TransportProvider {
  const list = () => call<DeviceHint[]>('transport_list', { kind });
  return {
    id: kind,
    availability: () => ({ ok: true }),
    list,
    // Without a hint (reconnect after flashing, an AI that skipped connection_list) the only device found is used.
    pick: async (hint) => new NativeTransport(kind, hint ?? onlyDevice(kind, await list())),
  };
}

function onlyDevice(kind: NativeKind, devices: DeviceHint[]): DeviceHint {
  if (devices.length === 1) return devices[0]!;
  if (devices.length > 1) throw new Error('Several devices were found. Choose one in the list.');
  throw new Error(kind === 'usb' ? 'No board found. Connect it over USB.' : 'No CaznicOS device found nearby. Is it switched on?');
}
