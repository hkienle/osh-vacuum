/**
 * Bluetooth over Web Bluetooth (PLAN §6.1): Nordic UART Service. The app writes lines in pieces of at most 240 bytes
 * (write with response, so pieces arrive in order); the device notifies in pieces of MTU − 3. Both sides reassemble
 * at "\n" — the app's LineDecoder does that, this class only moves bytes.
 */
import type { Availability, Transport, TransportProvider } from '@caznic/app';

const NUS_SERVICE = '6e400001-b5a3-f393-e0a9-e50e24dcca9e';
const NUS_RX = '6e400002-b5a3-f393-e0a9-e50e24dcca9e'; // app → device
const NUS_TX = '6e400003-b5a3-f393-e0a9-e50e24dcca9e'; // device → app
const WRITE_PIECE = 240;
/** Connecting and finding the UART service may take this long; a device that went out of range never answers. */
const CONNECT_TIMEOUT_MS = 10_000;

class BleTransport implements Transport {
  readonly info: Transport['info'];
  private rx: BluetoothRemoteGATTCharacteristic | null = null;
  private tx: BluetoothRemoteGATTCharacteristic | null = null;
  private receiver: ((bytes: Uint8Array) => void) | null = null;
  private closer: ((reason?: string) => void) | null = null;
  private writing: Promise<void> = Promise.resolve();

  private readonly onNotify = (event: Event) => {
    const value = (event.target as BluetoothRemoteGATTCharacteristic).value;
    if (value) this.receiver?.(new Uint8Array(value.buffer, value.byteOffset, value.byteLength).slice());
  };

  private readonly onDisconnected = () => this.finish('Bluetooth connection lost');

  constructor(private readonly device: BluetoothDevice) {
    this.info = { kind: 'ble', label: device.name ?? 'Bluetooth' };
  }

  async open(): Promise<void> {
    const gatt = this.device.gatt;
    if (!gatt) throw new Error('This device has no GATT server');
    this.device.addEventListener('gattserverdisconnected', this.onDisconnected);
    let timer: ReturnType<typeof setTimeout> | undefined;
    const timeout = new Promise<never>((_, reject) => {
      timer = setTimeout(() => reject(new Error('The Bluetooth device did not answer')), CONNECT_TIMEOUT_MS);
    });
    try {
      await Promise.race([this.connectUart(gatt), timeout]);
    } catch (error) {
      // disconnect() also aborts a connect that is still pending, so the next attempt starts clean.
      this.device.removeEventListener('gattserverdisconnected', this.onDisconnected);
      gatt.disconnect();
      throw error;
    } finally {
      clearTimeout(timer);
    }
  }

  private async connectUart(gatt: BluetoothRemoteGATTServer): Promise<void> {
    const server = await gatt.connect();
    const service = await server.getPrimaryService(NUS_SERVICE);
    this.rx = await service.getCharacteristic(NUS_RX);
    this.tx = await service.getCharacteristic(NUS_TX);
    this.tx.addEventListener('characteristicvaluechanged', this.onNotify);
    await this.tx.startNotifications();
  }

  async close(): Promise<void> {
    this.device.removeEventListener('gattserverdisconnected', this.onDisconnected);
    this.tx?.removeEventListener('characteristicvaluechanged', this.onNotify);
    if (this.device.gatt?.connected) this.device.gatt.disconnect();
    this.finish('closed');
  }

  /** Writes are serialised so pieces of two lines never interleave. */
  write(bytes: Uint8Array): Promise<void> {
    const next = this.writing.then(async () => {
      const rx = this.rx;
      if (!rx) throw new Error('Not connected');
      for (let offset = 0; offset < bytes.length; offset += WRITE_PIECE) {
        await rx.writeValueWithResponse(bytes.slice(offset, offset + WRITE_PIECE));
      }
    });
    this.writing = next.catch(() => undefined);
    return next;
  }

  onData(cb: (bytes: Uint8Array) => void): void {
    this.receiver = cb;
  }

  onClose(cb: (reason?: string) => void): void {
    this.closer = cb;
  }

  private finish(reason: string): void {
    const closer = this.closer;
    this.closer = null;
    closer?.(reason);
  }
}

export function bleProvider(): TransportProvider {
  return {
    id: 'ble',
    availability(): Availability {
      if (!('bluetooth' in navigator)) return { ok: false, reason: 'This browser has no Web Bluetooth (use Chrome, Edge or the desktop app)' };
      if (!window.isSecureContext) return { ok: false, reason: 'Needs HTTPS' };
      return { ok: true };
    },
    async pick() {
      try {
        const device = await navigator.bluetooth.requestDevice({ filters: [{ namePrefix: 'Caznic' }], optionalServices: [NUS_SERVICE] });
        return new BleTransport(device);
      } catch {
        return null; // The user closed the chooser.
      }
    },
  };
}
