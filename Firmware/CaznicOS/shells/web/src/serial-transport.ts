/**
 * USB over Web Serial (PLAN §6.1): the ESP32-S3's USB-Serial-JTAG (VID 0x303A, PID 0x1001), a plain byte stream.
 *
 * Opening the port must not reset the chip. USB-Serial-JTAG resets when RTS is asserted without DTR, so both lines
 * are released together in one control request right after opening (to verify on hardware, PLAN §12).
 */
import type { Availability, DeviceHint, Transport, TransportProvider } from '@caznic/app';

const ESPRESSIF_VID = 0x303a;
const USB_JTAG_PID = 0x1001;

class SerialTransport implements Transport {
  readonly info: Transport['info'];
  private reader: ReadableStreamDefaultReader<Uint8Array> | null = null;
  private receiver: ((bytes: Uint8Array) => void) | null = null;
  private closer: ((reason?: string) => void) | null = null;
  private closing = false;
  private writing: Promise<void> = Promise.resolve();
  private readonly onDisconnect = (event: Event) => {
    if ((event as Event & { target: SerialPort }).target === this.port) this.finish('The USB cable was unplugged');
  };

  constructor(private port: SerialPort) {
    const { usbProductId } = port.getInfo();
    this.info = { kind: 'usb', label: usbProductId === USB_JTAG_PID ? 'USB' : 'Serial' };
  }

  async open(): Promise<void> {
    this.closing = false;
    this.port = await this.livePort();
    await this.port.open({ baudRate: 115200, bufferSize: 16384 });
    await this.port.setSignals({ dataTerminalReady: false, requestToSend: false }).catch(() => undefined);
    navigator.serial.addEventListener('disconnect', this.onDisconnect);
    void this.readLoop();
  }

  async close(): Promise<void> {
    this.closing = true;
    await this.reader?.cancel().catch(() => undefined);
    await this.port.close().catch(() => undefined);
    this.finish('closed');
  }

  /** Writes are serialised: the stream allows one writer at a time, and pieces of two lines must not interleave. */
  write(bytes: Uint8Array): Promise<void> {
    const next = this.writing.then(async () => {
      const writer = this.port.writable?.getWriter();
      if (!writer) throw new Error('The port is not open');
      try {
        await writer.write(bytes);
      } finally {
        writer.releaseLock();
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

  private async readLoop(): Promise<void> {
    try {
      while (this.port.readable && !this.closing) {
        this.reader = this.port.readable.getReader();
        try {
          for (;;) {
            const { value, done } = await this.reader.read();
            if (done) break;
            if (value) this.receiver?.(value);
          }
        } finally {
          this.reader.releaseLock();
          this.reader = null;
        }
      }
    } catch (error) {
      if (!this.closing) {
        await this.port.close().catch(() => undefined);
        this.finish(error instanceof Error ? error.message : 'The USB connection failed');
        return;
      }
    }
    this.finish(this.closing ? 'closed' : 'The USB connection ended');
  }

  /**
   * The port to open. A board that reset (reboot, flash) comes back as a new SerialPort object and the old one stays
   * dead, so a reconnect takes the one granted port of the same kind that appeared instead. With none or several
   * candidates it stays with the old object (and fails like before) rather than guess between two boards.
   */
  private async livePort(): Promise<SerialPort> {
    const granted = await navigator.serial.getPorts();
    if (granted.includes(this.port)) return this.port;
    const { usbVendorId, usbProductId } = this.port.getInfo();
    const same = granted.filter((p) => {
      const info = p.getInfo();
      return info.usbVendorId === usbVendorId && info.usbProductId === usbProductId && !p.readable;
    });
    return same.length === 1 ? same[0]! : this.port;
  }

  private finish(reason: string): void {
    navigator.serial.removeEventListener('disconnect', this.onDisconnect);
    const closer = this.closer;
    this.closer = null;
    closer?.(reason);
  }
}

/** Ports this site was already allowed to use, so the app can reconnect without the chooser. */
async function grantedPorts(): Promise<{ hint: DeviceHint; port: SerialPort }[]> {
  const ports = await navigator.serial.getPorts();
  return ports
    .filter((p) => p.getInfo().usbVendorId === ESPRESSIF_VID)
    .map((port, i) => {
      const { usbProductId } = port.getInfo();
      return { port, hint: { id: `usb-${usbProductId ?? 0}-${i}`, label: 'Caznic board', detail: 'USB, allowed before' } };
    });
}

export function serialProvider(): TransportProvider {
  return {
    id: 'usb',
    availability(): Availability {
      if (!('serial' in navigator)) return { ok: false, reason: 'This browser has no Web Serial (use Chrome, Edge or the desktop app)' };
      if (!window.isSecureContext) return { ok: false, reason: 'Needs HTTPS' };
      return { ok: true };
    },
    async pick(hint?: DeviceHint) {
      if (hint) {
        const match = (await grantedPorts()).find((g) => g.hint.id === hint.id);
        return match ? new SerialTransport(match.port) : null;
      }
      try {
        const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: ESPRESSIF_VID }] });
        return new SerialTransport(port);
      } catch {
        return null; // The user closed the chooser.
      }
    },
    async list() {
      return (await grantedPorts()).map((g) => g.hint);
    },
  };
}
