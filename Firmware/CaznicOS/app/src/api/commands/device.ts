/** The device itself: status, device settings (protection, power, Bluetooth), stop latch, arming, reboot, log. */
import { z } from 'zod';
import { defineCommand, type CommandContext } from '../registry';
import { Empty } from './common';
import { isUnsaved } from './graph';
import { getSession, requireSession } from '../../device/session';
import { AppError } from '../../protocol/errors';
import { getState } from '../../state/store';
import { askUser } from '../../state/confirm';
import { releaseAllHolds } from '../../device/holds';
import { armSentence, commandsSentence, configReach } from '../../model/reach';

const Ok = z.looseObject({});

const SettingsInput = z
  .object({
    name: z.string().min(1).max(24).optional().describe('Device name, also the Bluetooth name (applies at once)'),
    protect: z
      .object({
        current_a: z.number().min(1).max(24).optional().describe('Motor current limit in A'),
        cells: z.union([z.literal('auto'), z.number().int().min(3).max(7)]).optional().describe('Battery cells in series, or "auto"'),
        cell_min_v: z.number().min(2.5).max(3.7).optional().describe('Undervoltage cut-off per cell in V'),
        ntc_max_c: z.number().min(40).max(120).optional().describe('Over-temperature cut-off in °C'),
      })
      .optional(),
    power: z.object({ sleep_after_min: z.number().int().min(0).max(240).optional().describe('0 = never') }).optional(),
    ble: z.object({ mode: z.enum(['always', 'button', 'off']).optional().describe('always = advertise all the time; button = only for 2 min after PLUS and MINUS are held together for 2 s; off = no Bluetooth') }).optional(),
  })
  .describe('Any subset of the device settings');

/** Turning Bluetooth off over a Bluetooth link ends that link, button-only hides the device: ask first. */
async function confirmBluetoothChange(ctx: CommandContext, mode: string | undefined): Promise<void> {
  if (!mode || mode === 'always' || getSession()?.kind !== 'ble') return;
  const ok = await askUser({
    title: mode === 'off' ? 'Turn Bluetooth off?' : 'Bluetooth only after a button press?',
    body: mode === 'off'
      ? 'This app is connected over Bluetooth, so the connection ends. Change it back over USB.'
      : 'The connection stays, but the device is no longer visible: to connect again later, hold PLUS and MINUS together for 2 seconds.',
    confirm: mode === 'off' ? 'Turn off' : 'Change',
    danger: true,
    requestedBy: ctx.source,
  });
  if (!ok) throw new AppError('cancelled', 'Cancelled');
}

export const deviceCommands = {
  status: defineCommand({
    name: 'device.status',
    title: 'Device status',
    description: 'Name, firmware, safety and motor state, rails, battery, temperatures, active configuration and whether a preview runs.',
    input: Empty,
    needs: 'device',
    readOnly: true,
    run: async () => {
      const { device, configs, graph } = getState();
      const sys = device.sys;
      return {
        name: device.hello?.name,
        firmware: device.hello?.fw,
        safe_mode: device.hello?.safe_mode,
        active_configuration: configs.active,
        preview: graph.preview,
        unsaved: isUnsaved(),
        safety: sys?.safety,
        motor: sys?.motor,
        rails: sys?.rails,
        battery: sys?.bat,
        temperatures: sys?.temp,
        tick_us: sys?.tick_us,
        i2c_errors: sys?.i2c_err,
      };
    },
  }),

  getSettings: defineCommand({
    name: 'device.get_settings',
    title: 'Read device settings',
    description: 'Device name, protection limits, sleep timer and Bluetooth mode. These belong to the device, not to a configuration.',
    input: Empty,
    needs: 'device',
    readOnly: true,
    run: async () => {
      await requireSession().refreshSettings();
      return getState().device.settings;
    },
  }),

  setSettings: defineCommand({
    name: 'device.set_settings',
    title: 'Change device settings',
    description: 'Changes device settings (stored immediately on the device). Changing the Bluetooth mode over a Bluetooth connection asks the user first.',
    input: SettingsInput,
    needs: 'control',
    run: async (ctx, input) => {
      await confirmBluetoothChange(ctx, input.ble?.mode);
      const session = requireSession();
      await session.client.request('sys.set', input, { schema: Ok });
      await session.refreshSettings();
      return getState().device.settings;
    },
    summarize: (input) => describeSettings(input),
    describe: (input) => plainSettings(input),
  }),

  stop: defineCommand({
    name: 'device.stop',
    title: 'Stop',
    description: 'Stops motor and brush immediately and latches until reset. Works without control.',
    input: Empty,
    needs: 'device',
    urgent: true,
    run: async () => {
      const stop = requireSession().client.request('safety.stop', {}, { schema: Ok, timeoutMs: 1500, urgent: true });
      await Promise.all([stop, releaseAllHolds()]);
      return {};
    },
  }),

  resetStop: defineCommand({
    name: 'device.reset_stop',
    title: 'Release the stop',
    description: 'Clears the stop latch and faults that are no longer present.',
    input: Empty,
    needs: 'control',
    run: async () => {
      await requireSession().client.request('safety.reset', {}, { schema: Ok });
      return {};
    },
  }),

  arm: defineCommand({
    name: 'device.arm_outputs',
    title: 'Arm outputs during preview',
    description:
      'Allows motor, brush and actuator modules (relays, servos) to run while an unsaved preview is active (they are held off otherwise). With actuators in the configuration the person confirms what it lets move.',
    input: z.object({ armed: z.boolean() }),
    needs: 'control',
    run: async (ctx, input) => {
      const { graph, catalog } = getState();
      const reach = configReach(graph.doc.nodes, catalog.index);
      const beyond = reach.moves.some((m) => m !== 'the motor' && m !== 'the brush') || reach.commands.length > 0;
      if (input.armed && beyond) {
        const ok = await askUser({
          title: 'Arm the outputs?',
          body: [
            armSentence(reach),
            'STOP, a fault, the device menu and losing the app hold them again: the device sends the safe bytes of each module. That is best effort, not the hard cut of motor and brush, and the current limits do not see modules with their own supply.',
            commandsSentence(reach),
          ]
            .filter(Boolean)
            .join(' '),
          confirm: 'Arm',
          requestedBy: ctx.source,
        });
        if (!ok) throw new AppError('cancelled', 'Cancelled: the outputs stay held');
      }
      await requireSession().client.request('safety.arm', input, { schema: Ok });
      return {};
    },
    summarize: (input) => (input.armed ? 'armed' : 'disarmed'),
    describe: (input) => (input.armed ? 'on' : 'off'),
  }),

  reboot: defineCommand({
    name: 'device.reboot',
    title: 'Reboot',
    description: 'Reboots the device. "safe" starts without running a configuration (for recovering from a bad one).',
    input: z.object({ mode: z.enum(['normal', 'safe']).default('normal') }),
    needs: 'control',
    run: async (_ctx, input) => {
      await requireSession().client.request('sys.reboot', input, { schema: Ok });
      return {};
    },
    summarize: (input) => input.mode,
    describe: (input) => (input.mode === 'normal' ? '' : input.mode),
  }),

  log: defineCommand({
    name: 'device.log',
    title: 'Device log',
    description: 'Recent device log lines and events.',
    input: z.object({ n: z.number().int().min(1).max(500).default(100), since: z.number().optional().describe('Only entries after this time (ms since epoch)') }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      const entries = getState().device.log.filter((e) => input.since === undefined || e.at > input.since);
      return { entries: entries.slice(-input.n), connected: Boolean(getSession()) };
    },
  }),

  factoryReset: defineCommand({
    name: 'device.factory_reset',
    title: 'Factory reset',
    description: 'Erases all configurations, installed drivers and device settings, then reboots.',
    input: Empty,
    needs: 'control',
    mcp: false,
    destructive: true,
    run: async (ctx) => {
      const ok = await askUser({
        title: 'Erase everything on the device?',
        body: 'All stored configurations, installed drivers and device settings are erased. The device restarts with the default configuration.',
        confirm: 'Erase',
        danger: true,
        requestedBy: ctx.source,
      });
      if (!ok) throw new AppError('cancelled', 'Cancelled');
      await requireSession().client.request('sys.factory_reset', { confirm: 'erase' }, { schema: Ok });
      return {};
    },
  }),
};

/** The labels of the Settings screen, for activity lines in Simple mode. */
const SETTING_LABEL: Record<string, string> = {
  'protect.current_a': 'Current limit',
  'protect.cells': 'Battery cells',
  'protect.cell_min_v': 'Stop below',
  'protect.ntc_max_c': 'Temperature limit',
  'power.sleep_after_min': 'Sleep after',
  'ble.mode': 'Bluetooth',
};
const SETTING_UNIT: Record<string, string> = {
  'protect.current_a': ' A',
  'protect.cell_min_v': ' V per cell',
  'protect.ntc_max_c': ' °C',
  'power.sleep_after_min': ' min',
};

function plainSettings(input: z.output<typeof SettingsInput>): string {
  const parts: string[] = [];
  if (input.name) parts.push(`Name = "${input.name}"`);
  for (const [group, values] of Object.entries({ protect: input.protect, power: input.power, ble: input.ble })) {
    for (const [key, value] of Object.entries(values ?? {})) {
      const id = `${group}.${key}`;
      parts.push(`${SETTING_LABEL[id] ?? id} = ${String(value)}${SETTING_UNIT[id] ?? ''}`);
    }
  }
  return parts.join(', ');
}

function describeSettings(input: z.output<typeof SettingsInput>): string {
  const parts: string[] = [];
  if (input.name) parts.push(`name = "${input.name}"`);
  for (const [group, values] of Object.entries({ protect: input.protect, power: input.power, ble: input.ble })) {
    for (const [key, value] of Object.entries(values ?? {})) parts.push(`${group}.${key} = ${String(value)}`);
  }
  return parts.join(', ');
}
