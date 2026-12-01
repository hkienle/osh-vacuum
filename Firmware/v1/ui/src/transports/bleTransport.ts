import {
  NUS_RX_UUID,
  NUS_SERVICE_UUID,
  NUS_TX_UUID,
  mergeDeviceMessage,
  type DeviceMessage,
} from '../types/deviceTransport';
import { isRetryableGattSetupError } from './bleReconnect';

type LogFn = (message: string) => void;
type MessageFn = (data: DeviceMessage) => void;

export interface BleTransportOptions {
  onLog: LogFn;
  onMessage: MessageFn;
  onConnect?: () => void;
  onDisconnect?: (unexpected: boolean) => void;
}

interface FragmentAssembly {
  total: number;
  parts: Map<number, Uint8Array>;
  startedAt: number;
}

const FRAGMENT_ASSEMBLY_TIMEOUT_MS = 5000;
const GATT_PRE_CONNECT_SETTLE_MS = 250;
/** Brief pause after connect — long waits let macOS drop the link before discovery finishes. */
const GATT_POST_CONNECT_SETTLE_MS = 200;
const GATT_CONNECT_ATTEMPTS = 4;
const GATT_SETUP_ATTEMPTS = 4;
const GATT_DISCOVERY_TIMEOUT_MS = 12_000;
const GATT_CHARACTERISTIC_TIMEOUT_MS = 8_000;

function normalizeBleUuid(uuid: string): string {
  return uuid.toLowerCase();
}

async function withTimeout<T>(operation: Promise<T>, timeoutMs: number, timeoutMessage: string): Promise<T> {
  let timer: number | undefined;
  const timeoutPromise = new Promise<never>((_, reject) => {
    timer = window.setTimeout(() => reject(new Error(timeoutMessage)), timeoutMs);
  });
  try {
    return await Promise.race([operation, timeoutPromise]);
  } finally {
    if (timer !== undefined) {
      window.clearTimeout(timer);
    }
  }
}

function sleep(ms: number): Promise<void> {
  return new Promise((resolve) => window.setTimeout(resolve, ms));
}

export class BleTransport {
  private device: BluetoothDevice | null = null;
  private server: BluetoothRemoteGATTServer | null = null;
  private rxCharacteristic: BluetoothRemoteGATTCharacteristic | null = null;
  private txCharacteristic: BluetoothRemoteGATTCharacteristic | null = null;
  private notificationHandler: ((event: Event) => void) | null = null;
  private fragmentAssembly: FragmentAssembly | null = null;
  private disconnectListenerAttached = false;
  private userInitiatedDisconnect = false;
  private gattSetupInProgress = false;
  private setupAbortReject: ((error?: Error) => void) | null = null;
  private setupPromise: Promise<void> | null = null;
  private readonly options: BleTransportOptions;

  constructor(options: BleTransportOptions) {
    this.options = options;
  }

  get connected(): boolean {
    return this.device?.gatt?.connected ?? false;
  }

  get hasPairedDevice(): boolean {
    return this.device !== null;
  }

  get isSettingUp(): boolean {
    return this.gattSetupInProgress;
  }

  static isSupported(): boolean {
    return typeof navigator !== 'undefined' && 'bluetooth' in navigator;
  }

  async connect(): Promise<void> {
    if (!BleTransport.isSupported()) {
      throw new Error('Web Bluetooth is not supported in this browser');
    }

    const bluetooth = navigator.bluetooth;
    if (!bluetooth) {
      throw new Error('Web Bluetooth is not available');
    }

    this.userInitiatedDisconnect = false;
    this.resetPairedDevice();

    this.options.onLog('Requesting BLE device (osh-vac)...');
    this.device = await bluetooth.requestDevice({
      filters: [{ services: [NUS_SERVICE_UUID] }],
      optionalServices: [NUS_SERVICE_UUID],
    });

    this.options.onLog(`Selected ${this.device.name ?? 'device'}`);
    this.attachDisconnectListener();
    await this.setupGattConnection();
    this.options.onLog('Connected via Bluetooth');
    this.options.onConnect?.();
  }

  async reconnect(): Promise<void> {
    if (!this.device) {
      throw new Error('Choose the device again to reconnect via Bluetooth');
    }
    this.userInitiatedDisconnect = false;
    await this.setupGattConnection();
    this.options.onLog('Reconnected via Bluetooth');
    this.options.onConnect?.();
  }

  /** Clear pairing so the next connect() must show the device picker. */
  forgetDevice(): void {
    this.userInitiatedDisconnect = true;
    this.teardownGattState();
    if (this.device) {
      this.device.removeEventListener('gattserverdisconnected', this.handleGattDisconnected);
    }
    this.device = null;
    this.disconnectListenerAttached = false;
    this.userInitiatedDisconnect = false;
  }

  /** Drop GATT without clearing the device (e.g. connection timeout). */
  dropConnection(): void {
    this.teardownGattState();
    if (this.device?.gatt?.connected) {
      this.device.gatt.disconnect();
    }
  }

  disconnect(): void {
    this.userInitiatedDisconnect = true;
    this.teardownGattState();
    if (this.device?.gatt?.connected) {
      this.device.gatt.disconnect();
    }
    if (this.device) {
      this.device.removeEventListener('gattserverdisconnected', this.handleGattDisconnected);
    }
    this.device = null;
    this.disconnectListenerAttached = false;
    this.options.onLog('Disconnecting BLE...');
    this.userInitiatedDisconnect = false;
  }

  private teardownGattState(): void {
    this.fragmentAssembly = null;
    this.detachNotificationListener();
    this.server = null;
    this.rxCharacteristic = null;
    this.txCharacteristic = null;
  }

  private resetPairedDevice(): void {
    this.teardownGattState();
    if (this.device) {
      this.device.removeEventListener('gattserverdisconnected', this.handleGattDisconnected);
      if (this.device.gatt?.connected) {
        try {
          this.device.gatt.disconnect();
        } catch {
          // ignore
        }
      }
    }
    this.device = null;
    this.disconnectListenerAttached = false;
  }

  private attachDisconnectListener(): void {
    if (!this.device) {
      return;
    }
    this.device.removeEventListener('gattserverdisconnected', this.handleGattDisconnected);
    this.device.addEventListener('gattserverdisconnected', this.handleGattDisconnected);
    this.disconnectListenerAttached = true;
  }

  private handleGattDisconnected = (): void => {
    this.options.onLog('BLE disconnected');
    if (this.gattSetupInProgress && this.setupAbortReject) {
      const reject = this.setupAbortReject;
      this.setupAbortReject = null;
      reject(new Error('GATT disconnected during connection setup'));
    }
    this.teardownGattState();
    if (!this.userInitiatedDisconnect && !this.gattSetupInProgress) {
      this.options.onDisconnect?.(true);
    }
    this.userInitiatedDisconnect = false;
  };

  private isGattLinkUp(): boolean {
    return Boolean(this.device?.gatt?.connected && this.server?.connected);
  }

  private requireConnectedServer(): BluetoothRemoteGATTServer {
    if (!this.isGattLinkUp() || !this.server) {
      throw new Error('GATT disconnected during connection setup');
    }
    return this.server;
  }

  private waitForGattStability(durationMs: number): Promise<void> {
    const end = Date.now() + durationMs;
    return new Promise((resolve, reject) => {
      const tick = () => {
        if (!this.isGattLinkUp()) {
          reject(new Error('GATT disconnected during connection setup'));
          return;
        }
        if (Date.now() >= end) {
          resolve();
          return;
        }
        window.setTimeout(tick, 40);
      };
      tick();
    });
  }

  private beginSetupAbort(): Promise<never> {
    return new Promise<never>((_, reject) => {
      this.setupAbortReject = (error?: Error) => {
        reject(error ?? new Error('GATT disconnected during connection setup'));
      };
    });
  }

  private withSetupRace<T>(
    operation: Promise<T>,
    abortPromise: Promise<never>,
    timeoutMs: number,
    timeoutMessage: string,
  ): Promise<T> {
    return withTimeout(Promise.race([operation, abortPromise]), timeoutMs, timeoutMessage);
  }

  private async discoverNusService(
    server: BluetoothRemoteGATTServer,
    abortPromise: Promise<never>,
  ): Promise<BluetoothRemoteGATTService> {
    this.options.onLog('Discovering BLE services…');
    const targetUuid = normalizeBleUuid(NUS_SERVICE_UUID);

    try {
      const services = await this.withSetupRace(
        server.getPrimaryServices(),
        abortPromise,
        GATT_DISCOVERY_TIMEOUT_MS,
        'BLE service discovery timed out',
      );
      const matched = services.find((service) => normalizeBleUuid(service.uuid) === targetUuid);
      if (matched) {
        this.options.onLog('NUS service found');
        return matched;
      }
    } catch (error) {
      if (!isRetryableGattSetupError(error)) {
        throw error;
      }
    }

    const service = await this.withSetupRace(
      server.getPrimaryService(NUS_SERVICE_UUID),
      abortPromise,
      GATT_DISCOVERY_TIMEOUT_MS,
      'BLE service discovery timed out',
    );
    this.options.onLog('NUS service found');
    return service;
  }

  private detachNotificationListener(): void {
    if (this.txCharacteristic && this.notificationHandler) {
      this.txCharacteristic.removeEventListener('characteristicvaluechanged', this.notificationHandler);
    }
    this.notificationHandler = null;
    this.txCharacteristic = null;
  }

  private async setupGattConnection(): Promise<void> {
    if (this.setupPromise) {
      return this.setupPromise;
    }

    this.setupPromise = this.setupGattConnectionInner();
    try {
      await this.setupPromise;
    } finally {
      this.setupPromise = null;
    }
  }

  private async setupGattConnectionInner(): Promise<void> {
    if (!this.device?.gatt) {
      throw new Error('BLE device has no GATT server');
    }

    this.gattSetupInProgress = true;
    try {
      let lastError: unknown = null;

      for (let setupAttempt = 0; setupAttempt < GATT_SETUP_ATTEMPTS; setupAttempt++) {
        const abortPromise = this.beginSetupAbort();
        try {
          if (setupAttempt > 0) {
            this.options.onLog(`BLE setup retry ${setupAttempt + 1}/${GATT_SETUP_ATTEMPTS}…`);
            await sleep(350 * setupAttempt);
          }

          this.teardownGattState();
          this.server = await this.withSetupRace(
            this.ensureGattServer(),
            abortPromise,
            GATT_DISCOVERY_TIMEOUT_MS,
            'GATT connect timed out',
          );
          await this.withSetupRace(
            this.waitForGattStability(GATT_POST_CONNECT_SETTLE_MS),
            abortPromise,
            GATT_POST_CONNECT_SETTLE_MS + 1_000,
            'GATT link dropped during setup',
          );

          const server = this.requireConnectedServer();
          const service = await this.discoverNusService(server, abortPromise);

          this.options.onLog('Reading GATT characteristics…');
          this.rxCharacteristic = await this.withSetupRace(
            service.getCharacteristic(NUS_RX_UUID),
            abortPromise,
            GATT_CHARACTERISTIC_TIMEOUT_MS,
            'BLE RX characteristic timed out',
          );
          const txCharacteristic = await this.withSetupRace(
            service.getCharacteristic(NUS_TX_UUID),
            abortPromise,
            GATT_CHARACTERISTIC_TIMEOUT_MS,
            'BLE TX characteristic timed out',
          );
          this.txCharacteristic = txCharacteristic;

          this.notificationHandler = (event: Event) => {
            const target = event.target as BluetoothRemoteGATTCharacteristic;
            const value = target.value;
            if (!value) return;
            this.handleNotification(value);
          };
          txCharacteristic.addEventListener('characteristicvaluechanged', this.notificationHandler);

          this.options.onLog('Enabling BLE notifications…');
          await this.withSetupRace(
            txCharacteristic.startNotifications(),
            abortPromise,
            GATT_CHARACTERISTIC_TIMEOUT_MS,
            'BLE notification setup timed out',
          );
          this.options.onLog('BLE notifications enabled');
          return;
        } catch (error) {
          lastError = error;
          if (setupAttempt < GATT_SETUP_ATTEMPTS - 1 && isRetryableGattSetupError(error)) {
            continue;
          }
          throw error;
        } finally {
          this.setupAbortReject = null;
        }
      }

      throw lastError instanceof Error ? lastError : new Error('BLE setup failed');
    } finally {
      this.setupAbortReject = null;
      this.gattSetupInProgress = false;
    }
  }

  private async ensureGattServer(): Promise<BluetoothRemoteGATTServer> {
    const gatt = this.device!.gatt!;

    for (let attempt = 0; attempt < GATT_CONNECT_ATTEMPTS; attempt++) {
      if (attempt > 0) {
        this.options.onLog(`BLE GATT connect attempt ${attempt + 1}/${GATT_CONNECT_ATTEMPTS}…`);
        if (gatt.connected) {
          try {
            gatt.disconnect();
          } catch {
            // ignore
          }
          await sleep(300);
        }
        await sleep(400 * attempt);
      } else {
        await sleep(GATT_PRE_CONNECT_SETTLE_MS);
      }

      if (!gatt.connected) {
        this.options.onLog('Connecting GATT…');
        const server = await gatt.connect();
        if (server.connected) {
          this.options.onLog('GATT connected');
          return server;
        }
        continue;
      }

      if (gatt.connected) {
        this.options.onLog('GATT already connected');
        return gatt;
      }
    }

    throw new Error('GATT connect failed');
  }

  async send(message: object): Promise<void> {
    if (!this.rxCharacteristic) {
      this.options.onLog('Cannot send: BLE not connected');
      return;
    }
    const json = `${JSON.stringify(message)}\n`;
    const data = new TextEncoder().encode(json);
    await this.writeInChunks(data);
    this.options.onLog(`Sent: ${json.trim()}`);
  }

  private async writeInChunks(data: Uint8Array): Promise<void> {
    const chunkSize = 180;
    for (let offset = 0; offset < data.length; offset += chunkSize) {
      const chunk = data.slice(offset, offset + chunkSize);
      await this.rxCharacteristic!.writeValueWithoutResponse(chunk);
    }
  }

  private handleNotification(value: DataView): void {
    const bytes = new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
    if (bytes.length >= 4 && bytes[0] === 79 && bytes[1] === 86) {
      this.handleFragment(bytes[2], bytes[3], bytes.slice(4));
      return;
    }

    const text = new TextDecoder().decode(bytes);
    this.dispatchJson(text);
  }

  private handleFragment(index: number, total: number, payload: Uint8Array): void {
    const now = Date.now();
    if (
      this.fragmentAssembly &&
      now - this.fragmentAssembly.startedAt > FRAGMENT_ASSEMBLY_TIMEOUT_MS
    ) {
      this.options.onLog('BLE fragment assembly timed out, restarting…');
      this.fragmentAssembly = null;
    }

    if (!this.fragmentAssembly || this.fragmentAssembly.total !== total) {
      this.fragmentAssembly = { total, parts: new Map(), startedAt: now };
    }
    this.fragmentAssembly.parts.set(index, payload);
    if (this.fragmentAssembly.parts.size < total) {
      return;
    }

    const ordered: Uint8Array[] = [];
    for (let i = 0; i < total; i++) {
      const part = this.fragmentAssembly.parts.get(i);
      if (!part) return;
      ordered.push(part);
    }

    const totalLen = ordered.reduce((sum, part) => sum + part.length, 0);
    const merged = new Uint8Array(totalLen);
    let offset = 0;
    for (const part of ordered) {
      merged.set(part, offset);
      offset += part.length;
    }
    this.fragmentAssembly = null;
    this.dispatchJson(new TextDecoder().decode(merged));
  }

  private dispatchJson(text: string): void {
    try {
      const data = JSON.parse(text) as DeviceMessage;
      this.options.onMessage(data);
      this.options.onLog(`Received: ${text.length > 120 ? `${text.slice(0, 120)}…` : text}`);
    } catch {
      this.options.onLog(`Error parsing BLE JSON (${text.length} chars)`);
    }
  }

  dispose(): void {
    this.disconnect();
  }
}

export function mergeBleMessage(prev: DeviceMessage | null, data: DeviceMessage): DeviceMessage {
  return mergeDeviceMessage(prev, data);
}
