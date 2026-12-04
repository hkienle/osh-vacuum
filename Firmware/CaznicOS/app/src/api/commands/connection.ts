/** Connecting to a device over USB, Bluetooth or the simulator. Both links behave identically once connected. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { history } from '../edit';
import { DeviceSession, getSession, requireSession } from '../../device/session';
import type { DeviceHint, Transport, TransportProvider } from '../../platform';
import { allProviders, getProvider } from '../../device/transports';
import { dropAllHolds } from '../../device/holds';
import { preview } from '../../device/preview';
import { AppError, toAppError } from '../../protocol/errors';
import { getState, initialState, patch } from '../../state/store';
import { live } from '../../state/live';

/** The connection attempt under way, so `connection.cancel` can stop it. */
let attempt: { transport: Transport | null; cancelled: boolean } | null = null;

/** Remembered after a successful connect so the Connect screen can reconnect to it automatically. */
export const LAST_DEVICE_KEY = 'connection.last';

const TransportInput = z.enum(['usb', 'ble', 'sim']).describe('usb = cable, ble = Bluetooth, sim = simulator in the app');

/** Puts the device-related store slices back to their state before connecting. */
async function resetDeviceState(): Promise<void> {
  await preview.reset();
  const fresh = initialState();
  patch('device', fresh.device);
  patch('configs', fresh.configs);
  patch('graph', fresh.graph);
  history.reset();
  dropAllHolds();
  live.clear();
}

/**
 * Closes the current session the normal way: pending preview edits go out first, then the link closes and the app
 * returns to the Connect screen. Also used before flashing over the same USB port.
 */
export async function closeSession(): Promise<void> {
  await preview.flush().catch(() => undefined);
  await getSession()?.disconnect();
  await resetDeviceState();
  patch('connection', initialState().connection);
}

/** The listed device with `id`; throws `not_found` for an id that is no longer listed. */
async function findDevice(provider: TransportProvider, id: string | undefined): Promise<DeviceHint | undefined> {
  if (!id || !provider.list) return undefined;
  const hint = (await provider.list()).find((h) => h.id === id);
  if (!hint) throw new AppError('not_found', `No device "${id}". Call connection_list again.`);
  return hint;
}

export const connectionCommands = {
  transports: defineCommand({
    name: 'connection.transports',
    title: 'Available connection types',
    description: 'Lists USB, Bluetooth and simulator and whether each works in this app.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    mcp: false,
    run: async () => allProviders().map((p) => ({ id: p.id, ...p.availability(), listable: Boolean(p.list) })),
  }),

  list: defineCommand({
    name: 'connection.list',
    title: 'List devices',
    description: 'Devices that can be connected over the given transport. In a browser the user picks from a system dialog instead.',
    input: z.object({ transport: TransportInput }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      const provider = getProvider(input.transport);
      if (!provider) throw new AppError('unsupported', `No ${input.transport} transport in this app`);
      const availability = provider.availability();
      if (!availability.ok) throw new AppError('unsupported', availability.reason ?? 'Not available here');
      if (!provider.list) return { devices: [], note: 'The system shows its own device chooser when connecting.' };
      return { devices: await provider.list() };
    },
  }),

  connect: defineCommand({
    name: 'connection.connect',
    title: 'Connect a device',
    description: 'Connects to a device (id from connection_list) or to the simulator, and loads its configuration.',
    input: z.object({ transport: TransportInput, device: z.string().optional().describe('Device id from connection_list') }),
    needs: 'none',
    run: async (ctx, input) => {
      const provider = getProvider(input.transport);
      if (!provider) throw new AppError('unsupported', `No ${input.transport} transport in this app`);
      // Find the device before touching the current connection: a stale id must not cost a working link.
      const hint = await findDevice(provider, input.device);
      const current = { transport: null as Transport | null, cancelled: false };
      // Connecting again after the link was lost keeps the unsaved edits (if it is the same device).
      const resume = getState().connection.status === 'lost' && getState().connection.kind === input.transport;
      attempt = current;
      // Every handshake step checks for Cancel; closing the transport also ends a step that waits for an answer.
      const onStep = (step: string) => {
        if (current.cancelled) throw new AppError('cancelled', 'Connecting was cancelled');
        patch('connection', { step });
      };
      try {
        if (getSession()) await closeSession();
        patch('connection', { status: 'connecting', kind: input.transport, label: null, step: 'Choosing', error: null });
        const transport = await provider.pick(hint);
        current.transport = transport;
        if (!transport || current.cancelled) {
          await transport?.close().catch(() => undefined);
          patch('connection', { status: 'idle', step: null });
          return { connected: false };
        }
        const session = await DeviceSession.connect(transport, ctx.platform, onStep, resume);
        patch('connection', { status: 'ready', label: session.label, step: null });
        patch('ui', { devicePanel: null }); // the tab stays the one the person last used (restored after a reload)
        await ctx.platform.prefs.set(LAST_DEVICE_KEY, { transport: input.transport, device: hint?.id ?? null });
        const hello = getState().device.hello!;
        return { connected: true, device: hello.name, firmware: hello.fw, configuration: getState().configs.active };
      } catch (error) {
        const appError = current.cancelled ? new AppError('cancelled', 'Connecting was cancelled') : toAppError(error);
        const shown = appError.code === 'cancelled' ? null : { code: appError.code, message: appError.message, ...(appError.hint ? { hint: appError.hint } : {}) };
        patch('connection', { status: 'idle', step: null, error: shown });
        throw appError;
      } finally {
        if (attempt === current) attempt = null;
      }
    },
    summarize: (input, result) => (result.connected ? `${input.transport}: ${result.device}` : 'cancelled'),
    describe: (_input, result) => (result.connected ? (result.device ?? '') : 'cancelled'),
  }),

  cancel: defineCommand({
    name: 'connection.cancel',
    title: 'Cancel connecting',
    description: 'Stops a connection attempt that is under way.',
    input: Empty,
    needs: 'none',
    urgent: true,
    mcp: false,
    run: async () => {
      if (!attempt) return { cancelled: false };
      attempt.cancelled = true;
      await attempt.transport?.close().catch(() => undefined);
      return { cancelled: true };
    },
  }),

  takeControl: defineCommand({
    name: 'connection.take_control',
    title: 'Take control',
    description: 'Takes control of the device back after another app took it. The other app becomes view-only.',
    input: Empty,
    needs: 'device',
    run: async () => {
      await requireSession().takeControl();
      return { control: Boolean(getState().device.hello?.control) };
    },
  }),

  disconnect: defineCommand({
    name: 'connection.disconnect',
    title: 'Disconnect',
    description: 'Closes the connection. The device keeps running its active configuration; an unsaved preview is reverted by the device after 10 s.',
    input: Empty,
    needs: 'none',
    run: async () => {
      await closeSession();
      return {};
    },
  }),
};
