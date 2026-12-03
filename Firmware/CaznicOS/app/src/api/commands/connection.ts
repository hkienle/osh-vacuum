/** Connecting to a device over USB, Bluetooth or the simulator. Both links behave identically once connected. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { history } from '../edit';
import { DeviceSession, getSession } from '../../device/session';
import { allProviders, getProvider } from '../../device/transports';
import { dropAllHolds } from '../../device/holds';
import { preview } from '../../device/preview';
import { AppError, toAppError } from '../../protocol/errors';
import { getState, initialState, patch } from '../../state/store';
import { live } from '../../state/live';

/** Remembered after a successful connect so the Connect screen can reconnect to it automatically. */
export const LAST_DEVICE_KEY = 'connection.last';

const TransportInput = z.enum(['usb', 'ble', 'sim']).describe('usb = cable, ble = Bluetooth, sim = simulator in the app');

/** Puts the device-related store slices back to their state before connecting. */
function resetDeviceState(): void {
  const fresh = initialState();
  patch('device', fresh.device);
  patch('configs', fresh.configs);
  patch('graph', fresh.graph);
  history.reset();
  preview.reset();
  dropAllHolds();
  live.clear();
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
      const existing = getSession();
      if (existing) await existing.disconnect();
      resetDeviceState();

      const hints = input.device && provider.list ? await provider.list() : [];
      const hint = input.device ? hints.find((h) => h.id === input.device) : undefined;
      if (input.device && !hint) throw new AppError('not_found', `No device "${input.device}". Call connection_list again.`);

      patch('connection', { status: 'connecting', kind: input.transport, label: null, step: 'Choosing', error: null });
      try {
        const transport = await provider.pick(hint);
        if (!transport) {
          patch('connection', { status: 'idle', step: null });
          return { connected: false };
        }
        const session = await DeviceSession.connect(transport, ctx.platform, (step) => patch('connection', { step }));
        patch('connection', { status: 'ready', label: session.label, step: null });
        patch('ui', { tab: 'dashboard', devicePanel: null });
        await ctx.platform.prefs.set(LAST_DEVICE_KEY, { transport: input.transport, device: hint?.id ?? null });
        const hello = getState().device.hello!;
        return { connected: true, device: hello.name, firmware: hello.fw, configuration: getState().configs.active };
      } catch (error) {
        const appError = toAppError(error);
        patch('connection', { status: 'idle', step: null, error: { code: appError.code, message: appError.message, ...(appError.hint ? { hint: appError.hint } : {}) } });
        throw appError;
      }
    },
    summarize: (input, result) => (result.connected ? `${input.transport}: ${result.device}` : 'cancelled'),
  }),

  disconnect: defineCommand({
    name: 'connection.disconnect',
    title: 'Disconnect',
    description: 'Closes the connection. The device keeps running its active configuration; an unsaved preview is reverted by the device after 10 s.',
    input: Empty,
    needs: 'none',
    run: async () => {
      await preview.flush().catch(() => undefined);
      await getSession()?.disconnect();
      resetDeviceState();
      patch('connection', initialState().connection);
      return {};
    },
  }),
};
