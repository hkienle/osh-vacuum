/** The Qwiic I2C bus: scan, raw transfers to free addresses, bus recovery. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { requireSession } from '../../device/session';
import { I2cScanResult } from '../../protocol/messages';
import { formatAddr, parseAddr } from '../../model/catalog';
import { AppError } from '../../protocol/errors';
import { patch } from '../../state/store';

const AddrInput = z.union([z.number().int().min(0x08).max(0x77), z.string().regex(/^0x[0-9a-fA-F]{1,2}$/)]).describe('7-bit address, e.g. "0x44"');
const HexInput = z.string().regex(/^([0-9a-fA-F]{2})*$/, 'hex bytes, e.g. "fd" or "2c06"');

export const i2cCommands = {
  scan: defineCommand({
    name: 'i2c.scan',
    title: 'Scan the I2C bus',
    description:
      'Lists addresses that answer on the Qwiic bus, which module uses each, and matching drivers. A PCA9546 multiplexer is found by itself and the devices behind its channels are listed with mux_ch; adding one of them declares the multiplexer in the configuration.',
    input: z.object({ detect: z.boolean().optional().describe('Run each candidate driver\'s detect sequence') }),
    needs: 'device',
    readOnly: true,
    run: async (_ctx, input) => {
      const result = await requireSession().client.request('i2c.scan', { detect: Boolean(input.detect) }, { schema: I2cScanResult, timeoutMs: 8000 });
      const found = result.found.map((f) => ({ ...f, addr: formatAddr(parseAddr(f.addr)) }));
      patch('device', { bus: { found, mux: result.mux ?? null, truncated: result.truncated, at: Date.now() } });
      return { ...result, found };
    },
  }),

  transfer: defineCommand({
    name: 'i2c.transfer',
    title: 'Raw I2C transfer',
    description: 'Writes and/or reads bytes at an address no running module owns (for exploring a new device). The power monitor and the mux are protected.',
    input: z.object({
      addr: AddrInput,
      write: HexInput.optional(),
      read: z.number().int().min(0).max(64).optional().describe('Bytes to read after the write'),
      mux_ch: z.number().int().min(0).max(3).optional(),
    }),
    needs: 'control',
    run: async (_ctx, input) => {
      const addr = parseAddr(input.addr);
      if (!input.write && !input.read) throw new AppError('bad_args', 'Give bytes to write, a count to read, or both');
      return requireSession().client.request(
        'i2c.xfer',
        { addr, ...(input.mux_ch !== undefined ? { mux_ch: input.mux_ch } : {}), ...(input.write ? { w: input.write } : {}), ...(input.read ? { r: input.read } : {}) },
        { schema: z.looseObject({ r: z.string().optional(), ms: z.number().optional() }) },
      );
    },
    summarize: (input) => `${formatAddr(parseAddr(input.addr))}${input.write ? ` w ${input.write}` : ''}${input.read ? ` r ${input.read}` : ''}`,
  }),

  recover: defineCommand({
    name: 'i2c.recover',
    title: 'Recover the I2C bus',
    description: 'Clocks a stuck bus free and reports whether SDA and SCL are high again.',
    input: Empty,
    needs: 'control',
    run: async () => requireSession().client.request('i2c.recover', {}, { schema: z.looseObject({ sda: z.boolean(), scl: z.boolean() }) }),
  }),
};
