/**
 * Disconnecting from the Device panel against the simulator: back to the Connect screen, a question first when
 * changes are not stored, and no automatic reconnect afterwards.
 */
import { act, cleanup, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, beforeAll, beforeEach, describe, expect, it } from 'vitest';
import { InProcessSimTransport, readSimWasm } from '@caznic/sim/node';
import DevicePanel from './DevicePanel';
import { ConnectScreen } from '../connect/ConnectScreen';
import { PlatformProvider } from '../platform-context';
import { TooltipProvider } from '../components';
import { initApi, run } from '../../api';
import { history } from '../../api/edit';
import { LAST_DEVICE_KEY } from '../../api/commands/connection';
import { getState, initialState, useStore } from '../../state/store';
import { useConfirm } from '../../state/confirm';
import { useConnectFlow } from '../../state/connect-flow';
import { setProviders } from '../../device/transports';
import { getSession } from '../../device/session';
import type { DeviceHint, Platform } from '../../platform';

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

const board: DeviceHint = { id: '/dev/cu.usbmodem2101', label: 'Caznic-44A6' };
let wasm: ArrayBuffer;

beforeAll(async () => {
  wasm = await readSimWasm();
});

beforeEach(() => {
  prefs.clear();
  history.reset();
  useStore.setState(initialState());
  useConnectFlow.setState({ view: 'start', attempt: null, lastStep: null });
  setProviders([{ id: 'usb', availability: () => ({ ok: true }), list: async () => [board], pick: async () => new InProcessSimTransport({ wasmBinary: wasm, realTime: true }) }]);
});

afterEach(async () => {
  cleanup();
  await getSession()?.disconnect();
});

function wrap(children: React.ReactNode) {
  return (
    <PlatformProvider platform={platform}>
      <TooltipProvider>{children}</TooltipProvider>
    </PlatformProvider>
  );
}

describe('Disconnect', () => {
  it('returns to the Connect screen and does not connect again by itself', async () => {
    // The app starts and reconnects to the last device by itself.
    prefs.set(LAST_DEVICE_KEY, { transport: 'usb', device: board.id });
    const start = render(wrap(<ConnectScreen />));
    await waitFor(() => expect(getState().connection.status).toBe('ready'), { timeout: 10_000 });
    start.unmount();

    render(wrap(<DevicePanel />));
    fireEvent.click(screen.getByRole('button', { name: 'Disconnect' }));
    await waitFor(() => expect(getState().connection.status).toBe('idle'));
    expect(useConnectFlow.getState().view).toBe('configure');
    cleanup();

    // The Connect screen shows again, and stays there.
    render(wrap(<ConnectScreen />));
    expect(screen.getByText('Connect a device')).toBeTruthy();
    await act(() => new Promise((resolve) => setTimeout(resolve, 500)));
    expect(getState().connection.status).toBe('idle');
  }, 20_000);

  it('asks first when changes are not stored, and stays connected on No', async () => {
    await run('connection.connect', { transport: 'usb', device: board.id });
    await run('graph.set_params', { node: 'speed', params: { levels: [20, 40, 80] } });
    render(wrap(<DevicePanel />));

    fireEvent.click(screen.getByRole('button', { name: 'Disconnect' }));
    await waitFor(() => expect(useConfirm.getState().pending?.title).toBe('Disconnect with unsaved changes?'));
    await act(async () => useConfirm.getState().pending!.resolve(false));
    expect(getState().connection.status).toBe('ready');

    fireEvent.click(screen.getByRole('button', { name: 'Disconnect' }));
    await waitFor(() => expect(useConfirm.getState().pending).not.toBeNull());
    await act(async () => useConfirm.getState().pending!.resolve(true));
    await waitFor(() => expect(getState().connection.status).toBe('idle'));
  }, 20_000);
});
