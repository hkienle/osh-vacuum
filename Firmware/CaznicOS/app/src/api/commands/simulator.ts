/** Simulator-only controls (PLAN §7.9): plant values, fake modules on Qwiic and J40, injected sensor values, faults, time. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty, PortRefText } from './common';
import { requireSession } from '../../device/session';
import { AppError } from '../../protocol/errors';
import { getState } from '../../state/store';

const Ok = z.looseObject({});
const ChipSelect = z.enum(['io10', 'io2']);

function requireSimulator(): void {
  if (!getState().device.hello?.caps.includes('sim')) throw new AppError('unsupported', 'Only available when connected to the simulator');
}

export const simulatorCommands = {
  get: defineCommand({
    name: 'simulator.get',
    title: 'Simulator state',
    description: 'Simulated battery, temperature, motor model, fault and attached fake modules (Qwiic, J40 SPI and UART).',
    input: Empty,
    needs: 'device',
    readOnly: true,
    run: async () => {
      requireSimulator();
      return requireSession().client.request('sim.get', {}, { schema: Ok });
    },
  }),

  set: defineCommand({
    name: 'simulator.set',
    title: 'Change the simulation',
    description:
      'Simulator only: set plant values, attach or remove fake modules (they replay the driver\'s first test vector) on Qwiic (by address) or J40 (SPI by chip select, or the UART), inject a sensor value, raise a fault, change time speed.',
    input: z.object({
      // The ranges of sim/port_host/sim_cmds.c.
      battery_v: z.number().min(0).max(36).optional(),
      ntc_c: z.number().min(-40).max(150).nullable().optional().describe('°C; null is an open probe'),
      motor: z.object({ tacho: z.boolean().optional(), inertia_s: z.number().min(0.01).max(10).optional() }).optional(),
      fault: z.enum(['overcurrent', 'rail_3v3', 'rail_5v']).nullable().optional().describe('null clears it'),
      add_device: z
        .object({
          driver: z.string(),
          addr: z.union([z.number(), z.string()]).optional().describe('Qwiic modules: the I2C address'),
          mux_ch: z.number().int().min(0).max(3).optional(),
          cs: ChipSelect.optional().describe("SPI modules on J40: the chip select (default the driver's)"),
        })
        .optional(),
      remove_device: z
        .object({
          addr: z.union([z.number(), z.string()]).optional(),
          mux_ch: z.number().int().min(0).max(3).optional(),
          cs: ChipSelect.optional().describe('The SPI module on this chip select'),
          uart: z.boolean().optional().describe('The module on the J40 UART'),
        })
        .optional(),
      inject: z.object({ port: PortRefText, value: z.union([z.number(), z.boolean(), z.string(), z.null()]).describe('null stops injecting') }).optional(),
      speed: z.number().min(0).max(100).optional().describe('Time speed factor: 1 real time, 0 paused'),
    }),
    needs: 'device',
    run: async (_ctx, input) => {
      requireSimulator();
      const client = requireSession().client;
      const { add_device, remove_device, inject, speed, ...plant } = input;
      if (Object.keys(plant).length) await client.request('sim.set', plant, { schema: Ok });
      if (add_device) await client.request('sim.device.add', add_device, { schema: Ok });
      if (remove_device) await client.request('sim.device.remove', remove_device, { schema: Ok });
      if (inject) await client.request('sim.inject', inject, { schema: Ok });
      if (speed !== undefined) await client.request('sim.time', { speed }, { schema: Ok });
      return {};
    },
    summarize: (input) => Object.keys(input).join(', '),
  }),
};
