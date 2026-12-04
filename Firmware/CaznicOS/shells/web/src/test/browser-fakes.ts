/**
 * Stand-ins for the browser device APIs, just deep enough for the transports: a Web Serial port with real streams,
 * the `navigator.serial` registry, and a Web Bluetooth device with a Nordic UART service.
 */
import { vi } from 'vitest';

// ---------------------------------------------------------------------------------------------------------------------
// Web Serial

export class FakeSerialPort {
  readonly signals: SerialOutputSignals[] = [];
  readonly written: Uint8Array[] = [];
  readable: ReadableStream<Uint8Array> | null = null;
  writable: WritableStream<Uint8Array> | null = null;
  private controller: ReadableStreamDefaultController<Uint8Array> | null = null;

  constructor(private readonly info: SerialPortInfo = { usbVendorId: 0x303a, usbProductId: 0x1001 }) {}

  getInfo(): SerialPortInfo {
    return this.info;
  }

  async open(): Promise<void> {
    this.readable = new ReadableStream({ start: (c) => void (this.controller = c) });
    this.writable = new WritableStream({ write: (chunk) => void this.written.push(chunk) });
  }

  async close(): Promise<void> {
    this.readable = null;
    this.writable = null;
  }

  async setSignals(signals: SerialOutputSignals): Promise<void> {
    this.signals.push(signals);
  }

  /** Bytes from the device. */
  push(bytes: Uint8Array): void {
    this.controller?.enqueue(bytes);
  }
}

/** `navigator.serial`: hands out `chosen` from the chooser (or throws like a closed chooser) and lists `granted`. */
export function fakeSerial(granted: FakeSerialPort[], chosen: FakeSerialPort | null) {
  const listeners = new Set<(event: Event) => void>();
  return {
    requestPort: vi.fn(async () => {
      if (!chosen) throw new DOMException('No port selected by the user.', 'NotFoundError');
      return chosen;
    }),
    getPorts: vi.fn(async () => granted),
    /** The ports `getPorts` returns; tests change it to replug a board. */
    granted,
    addEventListener: (_type: string, fn: (event: Event) => void) => void listeners.add(fn),
    removeEventListener: (_type: string, fn: (event: Event) => void) => void listeners.delete(fn),
    /** Fires "disconnect" the way the browser does: dispatched at the port, seen on navigator.serial. */
    unplug(port: FakeSerialPort) {
      for (const fn of [...listeners]) fn({ type: 'disconnect', target: port } as unknown as Event);
    },
  };
}

// ---------------------------------------------------------------------------------------------------------------------
// Web Bluetooth

export class FakeCharacteristic extends EventTarget {
  value: DataView | undefined;
  readonly writes: Uint8Array[] = [];
  readonly writeValueWithResponse = vi.fn(async (bytes: Uint8Array) => {
    // A little latency, so overlapping writes would interleave if the transport did not serialise them.
    await new Promise((resolve) => setTimeout(resolve, 1));
    this.writes.push(bytes);
  });
  readonly startNotifications = vi.fn(async () => this);

  /** A notification from the device. */
  notify(bytes: Uint8Array): void {
    this.value = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    this.dispatchEvent(new Event('characteristicvaluechanged'));
  }
}

export class FakeBleDevice extends EventTarget {
  readonly rx = new FakeCharacteristic();
  readonly tx = new FakeCharacteristic();
  readonly gatt = {
    connected: false,
    connect: vi.fn(async () => {
      this.gatt.connected = true;
      return { getPrimaryService: async () => ({ getCharacteristic: async (uuid: string) => (uuid.startsWith('6e400002') ? this.rx : this.tx) }) };
    }),
    disconnect: vi.fn(() => {
      this.gatt.connected = false;
      this.dispatchEvent(new Event('gattserverdisconnected'));
    }),
  };

  constructor(readonly name = 'Caznic-1234') {
    super();
  }

  /** The link drops without the app asking. */
  drop(): void {
    this.gatt.connected = false;
    this.dispatchEvent(new Event('gattserverdisconnected'));
  }
}

/** Stubs `navigator` with the given device APIs and `window` as a secure (or insecure) context. */
export function stubBrowser(apis: Record<string, unknown>, secure = true): void {
  vi.stubGlobal('navigator', apis);
  vi.stubGlobal('window', { isSecureContext: secure });
}

export const bytes = (text: string) => new TextEncoder().encode(text);
export const text = (chunks: Uint8Array[]) => new TextDecoder().decode(concat(chunks));

function concat(chunks: Uint8Array[]): Uint8Array {
  const out = new Uint8Array(chunks.reduce((n, c) => n + c.length, 0));
  let offset = 0;
  for (const chunk of chunks) {
    out.set(chunk, offset);
    offset += chunk.length;
  }
  return out;
}

/** Lets pending stream reads and microtasks settle. */
export const settle = () => new Promise((resolve) => setTimeout(resolve, 0));
