/**
 * The J40 expansion header (proposal §2): raw SPI and UART transfers for exploring a new module before its driver
 * exists. A chip select, IO2 or the UART that a running module owns is refused by the device (in_use).
 */
import { z } from 'zod';
import { defineCommand, type CommandContext } from '../registry';
import { requireSession } from '../../device/session';
import { AppError } from '../../protocol/errors';
import type { ConfigNode } from '../../protocol/messages';
import { getState } from '../../state/store';
import { askUser } from '../../state/confirm';

const J40_UART_ACK_KEY = 'hint.j40Uart';
const J40_UART_ACTUATOR_ACK_KEY = 'hint.j40UartActuator';

/**
 * A module on the J40 UART takes the pads from the debug console (proposal §2.1). The first time one of `nodes` would
 * do that the person agrees; the app remembers it. An actuator there gets a further warning, asked once as well: the
 * chip's ROM prints its boot text on these pads at every reset and wake-up (D2). Throws `cancelled` on no.
 */
export async function confirmJ40Uart(ctx: CommandContext, nodes: readonly ConfigNode[]): Promise<void> {
  const catalog = getState().catalog.index;
  const users = nodes.filter((n) => catalog.resources(n).includes('uart:j40'));
  const actuator = users.find((n) => catalog.get(n.type)?.driver?.actuator);
  const user = actuator ?? users[0];
  const askBasic = Boolean(user) && !(await ctx.platform.prefs.get<boolean>(J40_UART_ACK_KEY));
  const askActuator = Boolean(actuator) && !(await ctx.platform.prefs.get<boolean>(J40_UART_ACTUATOR_ACK_KEY));
  if (!user || (!askBasic && !askActuator)) return;
  const moves = actuator ? catalog.get(actuator.type)?.driver?.actuator?.moves : undefined;
  // Simple mode has no Device → Log to point to.
  const expert = getState().ui.mode === 'expert';
  const ok = await askUser({
    title: 'Use the J40 UART?',
    body: [
      `The J40 UART is used by this module (${catalog.title(user)}).${expert ? ' The debug log moves to the app (Device → Log).' : ''}`,
      moves
        ? `The chip prints a short boot text on these pins at every reset and wake-up, before CaznicOS takes them. A module with its own supply sees it: make sure the module that moves ${moves} ignores stray bytes.`
        : '',
    ]
      .filter(Boolean)
      .join(' '),
    confirm: 'Use it',
    requestedBy: ctx.source,
  });
  if (!ok) throw new AppError('cancelled', 'Cancelled: the J40 UART stays with the debug console');
  await ctx.platform.prefs.set(J40_UART_ACK_KEY, true);
  if (actuator) await ctx.platform.prefs.set(J40_UART_ACTUATOR_ACK_KEY, true);
}

const HexInput = z.string().regex(/^([0-9a-fA-F]{2}( ?))*$/, 'hex bytes, e.g. "9f" or "ff 01 86"');
const ChipSelect = z.enum(['io10', 'io2']);

const SpiResult = z.looseObject({ r: z.string(), ms: z.number().optional() });
const UartResult = z.looseObject({ rx: z.string(), got: z.number(), timeout: z.boolean() });

export const j40Commands = {
  spi: defineCommand({
    name: 'spi.transfer',
    title: 'Raw SPI transfer on J40',
    description:
      'One SPI transaction on J40 (SCK IO12, MOSI IO11, MISO IO13) with the chip select low: write bytes, then read a count (zeros go out meanwhile), or with duplex return what came in while writing. dc sets IO2 as a display\'s D/C line (chip select IO10 then).',
    input: z.object({
      cs: ChipSelect.optional().describe('Chip select: io10 (pin 5, default) or io2 (pin 13)'),
      write: HexInput.optional(),
      read: z.number().int().min(0).max(128).optional().describe('Bytes to read after the write'),
      duplex: z.boolean().optional().describe('Return the bytes clocked in while writing (no read count)'),
      hz: z.number().int().min(100_000).max(20_000_000).optional().describe('Clock, default 1 MHz'),
      mode: z.number().int().min(0).max(3).optional().describe('SPI mode 0–3, default 0'),
      dc: z.union([z.literal(0), z.literal(1)]).optional().describe('Level of IO2 as D/C: 0 command, 1 data'),
    }),
    needs: 'control',
    run: async (_ctx, input) => {
      if (!input.write && !input.read) throw new AppError('bad_args', 'Give bytes to write, a count to read, or both');
      const args = {
        ...(input.cs ? { cs: input.cs } : {}),
        ...(input.write ? { w: input.write } : {}),
        ...(input.read ? { r: input.read } : {}),
        ...(input.duplex ? { duplex: true } : {}),
        ...(input.hz !== undefined ? { hz: input.hz } : {}),
        ...(input.mode !== undefined ? { mode: input.mode } : {}),
        ...(input.dc !== undefined ? { dc: input.dc } : {}),
      };
      return requireSession().client.request('spi.xfer', args, { schema: SpiResult });
    },
    summarize: (input) => `${input.cs ?? 'io10'}${input.write ? ` w ${input.write}` : ''}${input.read ? ` r ${input.read}` : ''}`,
  }),

  uart: defineCommand({
    name: 'uart.transfer',
    title: 'Raw UART transfer on J40',
    description:
      'Opens the J40 UART (TX0 pin 11, RX0 pin 12) with these settings, drops stale bytes, sends bytes, then receives up to a count or an end byte within the timeout, and gives the pads back to the debug console. A device that does not answer gives timeout true, not an error.',
    input: z.object({
      baud: z.number().int().min(1200).max(1_000_000),
      format: z.string().regex(/^[78][NEO][12]$/).optional().describe('Data bits, parity, stop bits; default 8N1'),
      rs485: z.boolean().optional().describe('IO2 switches an RS-485 transceiver (high while sending)'),
      send: HexInput.optional(),
      receive: z.number().int().min(0).max(128).optional().describe('Bytes to wait for'),
      until: z.string().regex(/^[0-9a-fA-F]{2}$/).optional().describe('Stop after this byte, e.g. "0a"'),
      timeout_ms: z.number().int().min(1).max(2000).optional().describe('Default 100'),
      flush: z.boolean().optional().describe('Drop bytes that came before sending (default true)'),
    }),
    needs: 'control',
    run: async (_ctx, input) => {
      if (!input.send && !input.receive && !input.until) throw new AppError('bad_args', 'Give bytes to send, something to receive, or both');
      const args = {
        baud: input.baud,
        ...(input.format ? { format: input.format } : {}),
        ...(input.rs485 ? { rs485: true } : {}),
        ...(input.send ? { tx: input.send } : {}),
        ...(input.receive ? { rx: input.receive } : {}),
        ...(input.until ? { until: input.until } : {}),
        ...(input.timeout_ms !== undefined ? { timeout_ms: input.timeout_ms } : {}),
        ...(input.flush === false ? { flush: false } : {}),
      };
      return requireSession().client.request('uart.xfer', args, { schema: UartResult, timeoutMs: 5000 });
    },
    summarize: (input) => `${input.baud} baud${input.send ? ` tx ${input.send}` : ''}${input.receive ? ` rx ${input.receive}` : ''}`,
  }),
};
