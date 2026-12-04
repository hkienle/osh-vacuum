/**
 * Drivers (PLAN §5) for Qwiic (I2C) and J40 (SPI, UART) modules: read the authoring guide, list, check, test on real
 * hardware, install, remove, export.
 *
 * The intended loop for a new device, by a person or an AI: `drivers_guide` → `i2c_scan` / `i2c_transfer` (or
 * `spi_transfer` / `uart_transfer` on J40) to explore →
 * write the JSON → `drivers_validate` (format + test vectors) → `drivers_test` on the device with a bus trace →
 * `drivers_install` → use `drv:<id>` in the graph.
 */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { driverGuide, driverSchema } from '../docs';
import { getSession, requireSession } from '../../device/session';
import { addToLibrary, driverHeader, getOfflineDriverChecker, reachText, readLibrary, removeFromLibrary } from '../../device/drivers';
import { AppError } from '../../protocol/errors';
import { DriverCheckResult, DriverTestResult, XferHandle } from '../../protocol/messages';
import { getState } from '../../state/store';
import { askUser } from '../../state/confirm';
import { parseAddr } from '../../model/catalog';

const DriverJson = z.union([z.string(), z.record(z.string(), z.unknown())]).describe('Driver file as JSON text or object');
const DriverId = z.string().regex(/^[a-z][a-z0-9_]{1,23}$/).describe('Driver id, e.g. "sht40"');

const asText = (json: string | Record<string, unknown>) => (typeof json === 'string' ? json : JSON.stringify(json, null, 2));

async function readDriver(id: string): Promise<string> {
  return (await requireSession().fetchDocument('drv.read', { id }, XferHandle)).text;
}

export const driverCommands = {
  guide: defineCommand({
    name: 'drivers.guide',
    title: 'Driver authoring guide',
    description: 'How to write a driver: file format, ops, expressions, test vectors, examples. Without section: the table of contents. section "schema" returns the JSON Schema.',
    input: z.object({ section: z.string().optional() }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      if (input.section === 'schema') return { schema: await driverSchema() };
      const sections = await driverGuide();
      if (!input.section) return { sections: sections.map(({ id, title }) => ({ id, title })), hint: 'Call again with a section id, or "all".' };
      if (input.section === 'all') return { text: sections.map((s) => s.text).join('\n') };
      const section = sections.find((s) => s.id === input.section);
      if (!section) throw new AppError('not_found', `No section "${input.section}"`);
      return { text: section.text };
    },
  }),

  list: defineCommand({
    name: 'drivers.list',
    title: 'List drivers',
    description: 'Drivers on the device (bundled with the firmware or installed) and in the app\'s local library.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async (ctx) => {
      const library = await readLibrary(ctx.platform);
      return {
        device: getSession() ? getState().catalog.drivers : null,
        library: Object.values(library).map((text) => driverHeader(text)),
      };
    },
  }),

  get: defineCommand({
    name: 'drivers.get',
    title: 'Read a driver',
    description: 'Returns a driver file (from the device, or from the local library when not connected).',
    input: z.object({ id: DriverId }),
    needs: 'none',
    readOnly: true,
    run: async (ctx, input) => {
      const text = getSession() ? await readDriver(input.id) : (await readLibrary(ctx.platform))[input.id];
      if (!text) throw new AppError('not_found', `No driver "${input.id}"`);
      return { driver: JSON.parse(text) as unknown };
    },
  }),

  validate: defineCommand({
    name: 'drivers.validate',
    title: 'Check a driver',
    description: 'Checks a driver file against the format and runs its test vectors. Needs no hardware (uses the simulator when nothing is connected).',
    input: z.object({ json: DriverJson }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      const text = asText(input.json);
      driverHeader(text);
      const session = getSession();
      if (session) return session.sendDocument('drv.check', text, {}, DriverCheckResult);
      const checker = getOfflineDriverChecker();
      if (!checker) throw new AppError('unsupported', 'Connect a device or start the simulator to check drivers');
      return checker(text);
    },
  }),

  test: defineCommand({
    name: 'drivers.test',
    title: 'Test a driver on the device',
    description:
      'Runs a driver (JSON, or an installed id) against a real device: detect, init and a few polls, with a full bus trace. Nothing is installed. Qwiic drivers need addr; SPI drivers on J40 take cs; UART drivers need neither. An actuator moves during the test (the person confirms it), only while the outputs may run, and gets its safe bytes at the end.',
    input: z.object({
      json: DriverJson.optional(),
      id: DriverId.optional(),
      addr: z.union([z.number().int(), z.string()]).optional().describe('I2C address, e.g. "0x44" (Qwiic drivers)'),
      mux_ch: z.number().int().min(0).max(3).optional(),
      cs: z.enum(['io10', 'io2']).optional().describe("SPI drivers: the chip select the module is wired to (default the driver's)"),
      params: z.record(z.string(), z.unknown()).optional(),
      inputs: z.record(z.string(), z.unknown()).optional(),
      polls: z.number().int().min(1).max(20).default(3),
      as_test_vector: z.boolean().optional().describe('Also return the trace shaped as a test vector for the driver file'),
    }),
    needs: 'control',
    run: async (ctx, input) => {
      if (!input.json === !input.id) throw new AppError('bad_args', 'Give either json or id');
      const session = requireSession();
      const moves = input.json ? driverHeader(asText(input.json)).moves : getState().catalog.index.driver(input.id!)?.driver?.actuator?.moves;
      if (moves) {
        const ok = await askUser({
          title: 'Test the actuator on the device?',
          body: `The test moves ${moves}: init, a write with the given inputs and the polls run on the real module, then its safe bytes go out.`,
          confirm: 'Run the test',
          requestedBy: ctx.source,
        });
        if (!ok) throw new AppError('cancelled', 'Cancelled: nothing was sent');
      }
      const args = {
        ...(input.addr !== undefined ? { addr: parseAddr(input.addr) } : {}),
        polls: input.polls,
        trace: true,
        ...(input.mux_ch !== undefined ? { mux_ch: input.mux_ch } : {}),
        ...(input.cs !== undefined ? { cs: input.cs } : {}),
        ...(input.params ? { params: input.params } : {}),
        ...(input.inputs ? { inputs: input.inputs } : {}),
      };
      const result = input.json
        ? await session.sendDocument('drv.test', asText(input.json), args, DriverTestResult, 15_000)
        : await session.client.request('drv.test', { id: input.id, ...args }, { schema: DriverTestResult, timeoutMs: 15_000 });
      return input.as_test_vector ? { ...result, test_vector: toTestVector(result) } : result;
    },
    summarize: (input) => `${input.id ?? 'draft'}${input.addr !== undefined ? ` @ ${String(input.addr)}` : input.cs ? ` @ ${input.cs}` : ''}`,
    describe: (input, _result, names) => (input.id ? names.type(`drv:${input.id}`) : 'draft'),
  }),

  install: defineCommand({
    name: 'drivers.install',
    title: 'Install a driver',
    description: 'Installs a driver on the device (it becomes module type drv:<id>) and keeps a copy in the app\'s library. Give json, or the id of a driver in the app\'s library.',
    input: z.object({
      json: DriverJson.optional(),
      id: DriverId.optional().describe('A driver from the app\'s library (drivers_list)'),
      force: z.boolean().optional().describe('Replace an installed driver with the same or a newer version'),
    }),
    needs: 'control',
    run: async (ctx, input) => {
      if (!input.json === !input.id) throw new AppError('bad_args', 'Give either json or id');
      const text = input.json ? asText(input.json) : (await readLibrary(ctx.platform))[input.id!];
      if (!text) throw new AppError('not_found', `No driver "${input.id}" in the library`);
      const header = driverHeader(text);
      const reach = reachText(header);
      if (reach) {
        const ok = await askUser({
          title: `Install "${header.name}"?`,
          body: reach,
          confirm: 'Install',
          requestedBy: ctx.source,
        });
        if (!ok) throw new AppError('cancelled', 'Cancelled: the driver was not installed');
      }
      const result = await requireSession().sendDocument(
        'drv.install',
        text,
        { force: Boolean(input.force) },
        z.looseObject({ id: z.string(), version: z.string(), replaced: z.boolean().optional() }),
      );
      await addToLibrary(ctx.platform, text);
      // The catalog changed with the driver: download it again instead of trusting the cached version.
      await requireSession().refreshCatalog();
      return { ...result, type: `drv:${header.id}` };
    },
    summarize: (_input, result) => `${result.id} ${result.version}`,
    describe: (_input, result, names) => `${names.type(`drv:${result.id}`)} ${result.version}`,
  }),

  remove: defineCommand({
    name: 'drivers.remove',
    title: 'Remove a driver',
    description: 'Removes an installed driver from the device (bundled drivers stay). Refused while a configuration uses it.',
    input: z.object({ id: DriverId, from_library: z.boolean().optional().describe('Also delete the app\'s copy') }),
    needs: 'control',
    destructive: true,
    run: async (ctx, input) => {
      const ok = await askUser({
        title: `Remove driver "${input.id}"?`,
        body: 'Modules of this type stop working on this device until it is installed again.',
        confirm: 'Remove',
        danger: true,
        requestedBy: ctx.source,
      });
      if (!ok) throw new AppError('cancelled', 'Cancelled');
      await requireSession().client.request('drv.remove', { id: input.id }, { schema: z.looseObject({}) });
      if (input.from_library) await removeFromLibrary(ctx.platform, input.id);
      // The catalog changed with the driver: download it again instead of trusting the cached version.
      await requireSession().refreshCatalog();
      return {};
    },
    summarize: (input) => input.id,
    describe: (input, _result, names) => names.type(`drv:${input.id}`),
  }),

  openFile: defineCommand({
    name: 'drivers.open_file',
    title: 'Open a driver file',
    description: 'Opens a driver JSON file from disk, to check, test and install it.',
    input: Empty,
    needs: 'none',
    mcp: false,
    readOnly: true,
    run: async (ctx) => {
      const text = await ctx.platform.files.open('.json,application/json');
      if (text === null) return { opened: false as const };
      return { opened: true as const, json: text, ...driverHeader(text) };
    },
    summarize: (_input, result) => (result.opened ? `${result.id} ${result.version}` : 'cancelled'),
    describe: (_input, result, names) => (result.opened ? names.type(`drv:${result.id}`) : 'cancelled'),
  }),

  exportFile: defineCommand({
    name: 'drivers.export',
    title: 'Export a driver file',
    description: 'Saves a driver as <id>.json, ready to contribute to the drivers/ folder of the repository.',
    input: z.object({ id: DriverId }),
    needs: 'none',
    // A save dialog is for the person at the screen; an AI reads the file with drivers_get and writes it itself.
    mcp: false,
    run: async (ctx, input) => {
      const text = getSession() ? await readDriver(input.id) : (await readLibrary(ctx.platform))[input.id];
      if (!text) throw new AppError('not_found', `No driver "${input.id}"`);
      const pretty = JSON.stringify(JSON.parse(text), null, 2) + '\n';
      await ctx.platform.files.save(`${input.id}.json`, pretty);
      return { file: `${input.id}.json` };
    },
    summarize: (_input, result) => result.file,
    describe: (_input, result) => result.file,
  }),
};

/** Shapes a test run like a driver's `tests` entry (PLAN §5.3.4): init transcript, first poll, expected outputs. */
function toTestVector(result: z.output<typeof DriverTestResult>): Record<string, unknown> {
  const transcript = (phase: string, poll?: number) =>
    result.trace
      .filter((t) => t.phase === phase && (poll === undefined || t.poll === poll))
      .flatMap(transcriptLines);
  const outputs = result.polls[0]?.outputs ?? {};
  // Numbers get a tolerance; bools, text and null (= no valid value) must match exactly.
  const expect = Object.fromEntries(
    Object.entries(outputs).map(([port, value]) => [port, typeof value === 'number' ? [value, tolerance(value)] : value]),
  );
  return { name: 'recorded on device', init: transcript('init'), poll: transcript('poll', 0), expect };
}

/**
 * One traced transaction as test vector lines (docs/DRIVERS.md "Test vectors"). I2C: "w …", "r …", with an aux address
 * "w@0C …". SPI: "c …" / "d …" with a D/C line (else "w …"), "x …" for full duplex, then "r …" for what came back.
 * UART: "tx …", "rx …"; dropping stale bytes has no line.
 */
function transcriptLines(t: z.output<typeof DriverTestResult>['trace'][number]): string[] {
  if (t.tx) return [`tx ${t.tx}`];
  if (t.rx !== undefined) return [t.rx ? `rx ${t.rx}` : 'rx'];  // fewer bytes than asked: the device timed out
  if (t.flush) return [];
  if (t.x) return [`x ${t.x}`, ...(t.r ? [`r ${t.r}`] : [])];
  // Aux addresses are written "w@0C …" / "r@0C …".
  const aux = t.at ? `@${t.at.replace(/^0x/i, '').toUpperCase().padStart(2, '0')}` : '';
  const verb = t.dc === 0 ? 'c' : t.dc === 1 ? 'd' : `w${aux}`;
  return [...(t.w ? [`${verb} ${t.w}`] : []), ...(t.r ? [`r${aux} ${t.r}`] : [])];
}

/** 0.1 % of the value, at least 0.01: absorbs float formatting, not real differences. */
function tolerance(value: number): number {
  return Math.max(0.01, Math.abs(value) * 0.001);
}
