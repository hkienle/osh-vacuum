/**
 * The Connect screen against the real firmware core (the simulator) standing in for a board: the first choice,
 * searching and connecting with each step shown, a failure with Try again, and the guided setup of a new device from
 * plugging in to its name.
 */
import { act, cleanup, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import { InProcessSimTransport, readSimWasm } from '@caznic/sim/node';
import { ConnectScreen } from './ConnectScreen';
import { PlatformProvider } from '../platform-context';
import { TooltipProvider } from '../components';
import { initApi } from '../../api';
import { history } from '../../api/edit';
import { getState, initialState, useStore } from '../../state/store';
import { useConnectFlow } from '../../state/connect-flow';
import { useFlash } from '../../state/flash';
import { setProviders } from '../../device/transports';
import { getSession } from '../../device/session';
import type { DeviceHint, Flasher, FlashProgress, Platform, Transport, TransportProvider } from '../../platform';

const prefs = new Map<string, unknown>();
const platform: Platform = {
  kind: 'desktop',
  version: '0.0.0-test',
  transports: [],
  flasher: null,
  mcp: null,
  files: { save: async () => undefined, open: async () => null },
  prefs: { get: async <T,>(key: string) => prefs.get(key) as T | undefined, set: async (key, value) => void prefs.set(key, value) },
  openExternal: () => undefined,
};

initApi(platform);

let wasm: ArrayBuffer;
const board: DeviceHint = { id: '/dev/cu.usbmodem2101', label: 'ESP32-S3' };
const nearby: DeviceHint = { id: 'ble-1', label: 'Caznic-44A6', rssi: -61 };

beforeAll(async () => {
  wasm = await readSimWasm();
});

beforeEach(() => {
  prefs.clear();
  history.reset();
  useStore.setState(initialState());
  useConnectFlow.setState({ view: 'start', setupStep: 'plug', port: '', erase: true, attempt: null, lastStep: null });
  useFlash.setState({ dialog: false, running: false, progress: null, error: null, inline: false });
});

afterEach(async () => {
  cleanup();
  await getSession()?.disconnect();
});

const simulator = () => new InProcessSimTransport({ wasmBinary: wasm, realTime: true });

/** A transport kind whose devices are listed by the app (desktop) and opened by `open`. */
function provider(id: 'usb' | 'ble', devices: () => Promise<DeviceHint[]>, open: () => Transport): TransportProvider {
  return { id, availability: () => ({ ok: true }), list: devices, pick: async () => open() };
}

function show(flasher: Flasher | null = null) {
  // The App API and the screen share the platform, as in the app.
  platform.flasher = flasher;
  render(
    <PlatformProvider platform={platform}>
      <TooltipProvider>
        <ConnectScreen />
      </TooltipProvider>
    </PlatformProvider>,
  );
}

describe('Connect screen', () => {
  it('starts with the choice between a new device and configuring one', () => {
    setProviders([]);
    show();
    expect(screen.getByText('New device')).toBeTruthy();
    expect(screen.getByText('Configure')).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Try without a device' })).toBeTruthy();
  });

  it('shows the search, the device clicked and each step until the device is ready', async () => {
    // The scan answers when the test says so; connecting lists again and finds the device at once.
    let found!: (devices: DeviceHint[]) => void;
    const scan = new Promise<DeviceHint[]>((resolve) => (found = resolve));
    setProviders([provider('ble', () => scan, simulator)]);
    show();
    fireEvent.click(screen.getByText('Configure'));
    fireEvent.click(screen.getByText('Bluetooth'));

    expect(screen.getByText('Searching for Bluetooth devices…')).toBeTruthy();
    expect(screen.getByText('Searching…')).toBeTruthy();
    await act(async () => found([nearby]));
    expect(screen.getByText('1 Bluetooth device found')).toBeTruthy();

    fireEvent.click(screen.getByText('Caznic-44A6'));
    // At once: the row says it connects and the steps start.
    expect(await screen.findByText('Connecting to Caznic-44A6')).toBeTruthy();
    expect(screen.getAllByText('Connecting…').length).toBeGreaterThan(0);
    expect(screen.getByText('Saying hello to CaznicOS')).toBeTruthy();

    await waitFor(() => expect(getState().connection.status).toBe('ready'), { timeout: 10_000 });
    expect(getState().device.settings).not.toBeNull();
  }, 20_000);

  it('explains a failure and tries the same device again', async () => {
    const open = vi.fn<() => Transport>(() => {
      const transport = simulator();
      return Object.assign(transport, { open: () => Promise.reject(new Error('The port is busy')) });
    });
    setProviders([provider('usb', async () => [board], open)]);
    show();
    fireEvent.click(screen.getByText('Configure'));
    fireEvent.click(screen.getByText('USB'));
    fireEvent.click(await screen.findByText('ESP32-S3'));

    expect(await screen.findByRole('alert')).toBeTruthy();
    expect(screen.getByText('Could not connect while opening the link')).toBeTruthy();
    expect(screen.getByText('The port is busy')).toBeTruthy();

    open.mockImplementation(simulator);
    fireEvent.click(screen.getByRole('button', { name: 'Try again' }));
    await waitFor(() => expect(getState().connection.status).toBe('ready'), { timeout: 10_000 });
    expect(open).toHaveBeenCalledTimes(2);
  }, 20_000);
});

describe('New device setup', () => {
  /** Reports every stage like the real flashers, then finishes. */
  function fakeFlasher(): Flasher & { calls: unknown[] } {
    const calls: unknown[] = [];
    return {
      calls,
      availability: () => ({ ok: true }),
      manifest: async () => ({ version: '1.2.3', chip: 'esp32s3', layouts: [{ flashMb: 16, parts: [] }] }),
      async flash(opts, onProgress: (p: FlashProgress) => void) {
        calls.push(opts);
        for (const stage of ['connect', 'detect', 'erase', 'write', 'verify', 'reset'] as const) onProgress({ stage, fraction: 0.5 });
      },
    };
  }

  it('guides from plugging in through installing to the first connection and the name', async () => {
    const flasher = fakeFlasher();
    setProviders([provider('usb', async () => [board], simulator)]);
    show(flasher);
    fireEvent.click(screen.getByText('New device'));

    expect(await screen.findByText(/Found ESP32-S3/)).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Next' }));
    expect(await screen.findByText('Install CaznicOS 1.2.3')).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Erase and install' }));

    // Installing → restart → first connection, each by itself.
    await screen.findByText('CaznicOS is installed', undefined, { timeout: 5000 });
    expect(flasher.calls).toEqual([{ erase: true, hint: board }]);
    expect(useFlash.getState().inline).toBe(true); // shown in the setup, not in the dialog
    await screen.findByText('First connection', undefined, { timeout: 8000 });
    await screen.findByRole('heading', { name: 'Give it a name' }, { timeout: 10_000 });
    expect(getState().connection.status).toBe('ready');

    const name = screen.getByRole('textbox', { name: 'Device name' });
    fireEvent.change(name, { target: { value: 'Garage vacuum' } });
    fireEvent.blur(name);
    fireEvent.click(screen.getByRole('button', { name: 'Save' }));
    expect(await screen.findByText('Garage vacuum is ready', undefined, { timeout: 5000 })).toBeTruthy();
    expect(getState().device.settings?.name).toBe('Garage vacuum');

    // One way on: the dashboard.
    fireEvent.click(screen.getByRole('button', { name: 'Start' }));
    expect(getState().ui.tab).toBe('dashboard');
    expect(useConnectFlow.getState().view).not.toBe('setup');
  }, 40_000);

  it('says so when this browser cannot install firmware', () => {
    setProviders([]);
    show({ ...fakeFlasher(), availability: () => ({ ok: false, reason: 'This browser has no Web Serial' }) });
    fireEvent.click(screen.getByText('New device'));
    expect(screen.getByText('This browser cannot install firmware')).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Configure a device' })).toBeTruthy();
  });
});
