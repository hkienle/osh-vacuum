/**
 * Drivers (PLAN §5) for Qwiic (I2C) and J40 (SPI, UART) modules, and custom blocks (code packages, M23): read the
 * authoring guide, list, build, check, test on real hardware, install, remove, export.
 *
 * The intended loop for a new device, by a person or an AI: `drivers_guide` → `i2c_scan` / `i2c_transfer` (or
 * `spi_transfer` / `uart_transfer` on J40) to explore →
 * write the JSON → `drivers_validate` (format + test vectors) → `drivers_test` on the device with a bus trace →
 * `drivers_install` → use `drv:<id>` in the graph.
 *
 * A code package (proposal §1.8) adds `drivers_build` first: it compiles the C sources and keeps the bundle (.czpkg) in
 * the app's library, so validate, test and install take its id. The module travels beside the manifest (`wasm`), and a
 * device that holds it already skips the upload.
 */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { driverGuide, driverSchema } from '../docs';
import { getSession, requireSession } from '../../device/session';
import {
  addToLibrary,
  driverHeader,
  getOfflineDriverChecker,
  libraryPackage,
  libraryPackageBySha,
  reachText,
  readLibrary,
  removeFromLibrary,
  type DriverHeader,
} from '../../device/drivers';
import { isBundleText, isPackageManifest, manifestObject, readBundle, sha256Hex, writeBundle, type PackageBundle } from '../../device/package';
import { AppError } from '../../protocol/errors';
import { DriverCheckResult, DriverReadResult, DriverTestResult, XferHandle } from '../../protocol/messages';
import { getState } from '../../state/store';
import { askUser } from '../../state/confirm';
import { parseAddr } from '../../model/catalog';
import { NO_SOURCE } from '../../ui/strings';

const DriverJson = z.union([z.string(), z.record(z.string(), z.unknown())]).describe('Driver file as JSON text or object');
const DriverId = z.string().regex(/^[a-z][a-z0-9_]{1,23}$/).describe('Driver id, e.g. "sht40"');
const Bundle = z.string().describe('A code package: the text of its .czpkg bundle');
const PackageFilesInput = z
  .record(z.string(), z.string())
  .describe('The package by path: "driver.json", "src/<name>.c", "src/<name>.h", optional LICENSE* and README*');

/** Files that may go into a build besides driver.json (the bundle's own rule, M23 contract §2.6). */
const SOURCE_FILE = /^(src\/[A-Za-z0-9_.-]+\.(c|h)|LICENSE[A-Za-z0-9_.-]*|README[A-Za-z0-9_.-]*)$/;
/** Characters of compiler output a failed build returns; the diagnostics carry the rest. */
const LOG_TAIL = 4000;

const InstallResult = z.looseObject({ id: z.string(), version: z.string(), replaced: z.boolean().optional() });

const asText = (json: string | Record<string, unknown>) => (typeof json === 'string' ? json : JSON.stringify(json, null, 2));

async function readDriver(id: string): Promise<string> {
  return (await requireSession().fetchDocument('drv.read', { id }, XferHandle)).text;
}

/** A driver the caller named: a declarative file's text, or a code package with its module. */
type Driver = { kind: 'file'; text: string; header: DriverHeader } | { kind: 'package'; text: string; header: DriverHeader; bundle: PackageBundle };

/**
 * Resolves `json`, `bundle` or a library `id` to a driver. A bundle given as `json` (an opened .czpkg file) counts as
 * a bundle; a package's bare driver.json is refused, because the device needs its module too.
 */
async function resolveDriver(platform: Parameters<typeof readLibrary>[0], input: { json?: string | Record<string, unknown>; bundle?: string; id?: string }): Promise<Driver> {
  let text: string;
  if (input.bundle !== undefined) text = input.bundle;
  else if (input.json !== undefined) text = asText(input.json);
  else {
    const stored = (await readLibrary(platform))[input.id!];
    if (!stored) throw new AppError('not_found', `No driver "${input.id}" in the library`);
    text = stored;
  }
  if (isBundleText(text)) {
    const bundle = await readBundle(text);
    return { kind: 'package', text, header: driverHeader(text), bundle };
  }
  if (input.bundle !== undefined) throw new AppError('invalid_driver', 'Not a package file: "czpkg" is missing');
  const header = driverHeader(text);
  if (header.code) {
    throw new AppError('bad_args', `"${header.id}" is a code package: give its .czpkg bundle, or build it with drivers_build and use its id`);
  }
  return { kind: 'file', text, header };
}

/** Exactly one of the given keys is set. */
function exactlyOne(input: Record<string, unknown>, keys: string[]): void {
  if (keys.filter((k) => input[k] !== undefined).length !== 1) throw new AppError('bad_args', `Give exactly one of ${keys.join(', ')}`);
}

/** The installed package's module as the catalog states it, or null for a declarative driver. */
function installedCode(id: string) {
  return getState().catalog.index.get(`drv:${id}`)?.driver?.code ?? null;
}

export const driverCommands = {
  guide: defineCommand({
    name: 'drivers.guide',
    title: 'Driver authoring guide',
    description:
      'How to write a driver: file format, ops, expressions, test vectors, examples; section "code" covers custom blocks in C. Without section: the table of contents. section "schema" returns the JSON Schema.',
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
    description:
      "Drivers on the device (bundled with the firmware or installed) and in the app's local library. Code packages are marked: `code` (\"wasm\" or \"native\") and `bytes` on the device, `code` and `package` (size and SHA-256 of the module) in the library.",
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async (ctx) => {
      const library = await readLibrary(ctx.platform);
      return {
        device: getSession() ? getState().catalog.drivers : null,
        library: Object.values(library).flatMap((text) => {
          try {
            return [driverHeader(text)];
          } catch {
            return [];  // a damaged entry is not worth failing the list for
          }
        }),
      };
    },
  }),

  get: defineCommand({
    name: 'drivers.get',
    title: 'Read a driver',
    description:
      'Returns a driver file (from the device, or from the local library when not connected). For a code package also `code`: the module\'s sha256 and bytes, and its sources by path when this app\'s library has exactly that build (else null).',
    input: z.object({ id: DriverId }),
    needs: 'none',
    readOnly: true,
    run: async (ctx, input) => {
      if (getSession()) {
        const driver = manifestObject(await readDriver(input.id));
        if (!isPackageManifest(driver)) return { driver };
        const code = installedCode(input.id);
        const sha256 = String((driver.code as { wasm_sha256?: unknown }).wasm_sha256 ?? code?.sha256 ?? '');
        const listed = getState().catalog.drivers.find((d) => d.id === input.id);
        const bundle = await libraryPackageBySha(ctx.platform, input.id, sha256);
        return {
          driver,
          code: {
            sha256,
            bytes: code?.bytes ?? listed?.bytes ?? bundle?.wasm.length ?? 0,
            ...(code?.backend ? { backend: code.backend } : {}),
            sources: bundle ? bundle.files : null,
            ...(bundle ? {} : { note: NO_SOURCE }),
          },
        };
      }
      const text = (await readLibrary(ctx.platform))[input.id];
      if (!text) throw new AppError('not_found', `No driver "${input.id}"`);
      if (!isBundleText(text)) return { driver: JSON.parse(text) as Record<string, unknown> };
      const bundle = await readBundle(text);
      return { driver: manifestObject(bundle.manifest), code: { sha256: bundle.sha256, bytes: bundle.wasm.length, sources: bundle.files } };
    },
  }),

  build: defineCommand({
    name: 'drivers.build',
    title: 'Build a code package',
    description:
      'Compiles a code package (driver.json and C sources; drivers_guide section "code") to WebAssembly and keeps it in the app\'s library as a .czpkg bundle, so drivers_validate, drivers_test and drivers_install take its id. Give files, or the id of a library package to build it again. Returns the compiler\'s diagnostics; never the module. Needs the desktop app.',
    input: z.object({ files: PackageFilesInput.optional(), id: DriverId.optional().describe('A code package in the app\'s library') }),
    needs: 'none',
    run: async (ctx, input) => {
      exactlyOne(input, ['files', 'id']);
      const build = ctx.platform.buildDriver;
      if (!build) throw new AppError('unsupported', 'Building needs the desktop app or `caznic-tool driver build`');
      const files = input.files ?? (await libraryFiles(ctx.platform, input.id!));
      if (typeof files['driver.json'] !== 'string') throw new AppError('bad_args', 'files needs "driver.json"');
      const stray = Object.keys(files).find((path) => path !== 'driver.json' && !SOURCE_FILE.test(path));
      if (stray) throw new AppError('bad_args', `"${stray}" does not belong to a package: only driver.json, src/*.c, src/*.h, LICENSE* and README*`);
      const result = await build(files);
      const id = idOf(result.manifest) ?? idOf(files['driver.json']) ?? input.id ?? '';
      if (!result.ok || !result.wasm) {
        return { ok: false, id, diagnostics: result.diagnostics, ms: result.ms, log: result.log.slice(-LOG_TAIL) };
      }
      const sources = Object.fromEntries(Object.entries(files).filter(([path]) => path !== 'driver.json' && path !== 'src/cz_ports.h'));
      const text = await writeBundle({ manifest: result.manifest, files: { ...sources, 'src/cz_ports.h': result.portsHeader }, wasm: result.wasm });
      await addToLibrary(ctx.platform, text);
      return { ok: true, id, bytes: result.wasm.length, sha256: result.sha256 ?? (await sha256Hex(result.wasm)), diagnostics: result.diagnostics, ms: result.ms };
    },
    summarize: (_input, result) => `${result.id}: ${result.ok ? `${result.bytes} bytes` : 'failed'}`,
    describe: (_input, result, names) => `${names.type(`drv:${result.id}`)}${result.ok ? '' : ': failed'}`,
  }),

  validate: defineCommand({
    name: 'drivers.validate',
    title: 'Check a driver',
    description:
      'Checks a driver file against the format and runs its test vectors. Give json, a code package\'s bundle, or the id of a driver in the app\'s library. Needs no hardware for driver files (uses the simulator when nothing is connected); a code package needs a device or the simulator.',
    input: z.object({ json: DriverJson.optional(), bundle: Bundle.optional(), id: DriverId.optional().describe('A driver in the app\'s library (drivers_list)') }),
    needs: 'none',
    readOnly: true,
    run: async (ctx, input) => {
      exactlyOne(input, ['json', 'bundle', 'id']);
      const driver = await resolveDriver(ctx.platform, input);
      const session = getSession();
      if (driver.kind === 'package') {
        if (!session) throw new AppError('unsupported', 'Connect a device or start the simulator to check a code package');
        return session.sendPackage('drv.check', driver.bundle.manifest, driver.bundle.wasm, {}, DriverCheckResult);
      }
      if (session) return session.sendDocument('drv.check', driver.text, {}, DriverCheckResult);
      const checker = getOfflineDriverChecker();
      if (!checker) throw new AppError('unsupported', 'Connect a device or start the simulator to check drivers');
      return checker(driver.text);
    },
  }),

  test: defineCommand({
    name: 'drivers.test',
    title: 'Test a driver on the device',
    description:
      'Runs a driver (JSON, a code package\'s bundle, or an id: a code package in the app\'s library, else an installed driver) against a real device: detect, init and a few polls, with a full bus trace; a code package also reports what its functions used against their limits, and its log. Nothing is installed. Qwiic drivers need addr; SPI drivers on J40 take cs; UART drivers and code logic need neither. An actuator moves during the test (the person confirms it), only while the outputs may run, and gets its safe bytes at the end.',
    input: z.object({
      json: DriverJson.optional(),
      bundle: Bundle.optional(),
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
      exactlyOne(input, ['json', 'bundle', 'id']);
      const session = requireSession();
      // An id names the library's package when there is one (the build just made), else what the device has installed.
      const fromLibrary = input.id ? await libraryPackage(ctx.platform, input.id) : null;
      const driver = input.id && !fromLibrary ? null : await resolveDriver(ctx.platform, input);
      const moves = driver ? driver.header.moves : getState().catalog.index.driver(input.id!)?.driver?.actuator?.moves;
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
      let result: z.output<typeof DriverTestResult>;
      let manifest: Record<string, unknown> | null = null;
      if (driver?.kind === 'package') {
        manifest = manifestObject(driver.bundle.manifest);
        result = await session.sendPackage('drv.test', driver.bundle.manifest, driver.bundle.wasm, args, DriverTestResult);
      } else if (driver) {
        result = await session.sendDocument('drv.test', driver.text, args, DriverTestResult, 15_000);
      } else {
        // The device runs an installed package's code before it answers (M23 contract §2.8: 30 s).
        const timeoutMs = installedCode(input.id!) ? 30_000 : 15_000;
        result = await session.client.request('drv.test', { id: input.id, ...args }, { schema: DriverTestResult, timeoutMs });
      }
      if (!input.as_test_vector) return result;
      const logic = manifest?.bus === 'none' ? Number(manifest.period_ms) : 0;
      return { ...result, test_vector: logic > 0 ? toLogicVector(result, logic, input) : toTestVector(result) };
    },
    summarize: (input) => `${input.id ?? 'draft'}${input.addr !== undefined ? ` @ ${String(input.addr)}` : input.cs ? ` @ ${input.cs}` : ''}`,
    describe: (input, _result, names) => (input.id ? names.type(`drv:${input.id}`) : 'draft'),
  }),

  install: defineCommand({
    name: 'drivers.install',
    title: 'Install a driver',
    description:
      "Installs a driver on the device (it becomes module type drv:<id>) and keeps a copy in the app's library. Give json, a code package's bundle, or the id of a driver in the app's library. The person confirms what a code package or a driver that moves or commands something can reach.",
    input: z.object({
      json: DriverJson.optional(),
      bundle: Bundle.optional(),
      id: DriverId.optional().describe('A driver from the app\'s library (drivers_list)'),
      force: z.boolean().optional().describe('Replace an installed driver with the same or a newer version'),
    }),
    needs: 'control',
    run: async (ctx, input) => {
      exactlyOne(input, ['json', 'bundle', 'id']);
      const driver = await resolveDriver(ctx.platform, input);
      const { header } = driver;
      const reach = reachText(header, getState().ui.mode === 'expert');
      if (reach) {
        const ok = await askUser({
          title: `Install "${header.name}"?`,
          body: reach,
          confirm: 'Install',
          requestedBy: ctx.source,
        });
        if (!ok) throw new AppError('cancelled', 'Cancelled: the driver was not installed');
      }
      const session = requireSession();
      const args = { force: Boolean(input.force) };
      const result = await (driver.kind === 'package'
        ? session.sendPackage('drv.install', driver.bundle.manifest, driver.bundle.wasm, args, InstallResult)
        : session.sendDocument('drv.install', driver.text, args, InstallResult)
      ).catch((error: unknown) => {
        // "Choose a different name" does not fit here: the same driver is installed already.
        if (error instanceof AppError && error.code === 'exists') {
          throw new AppError('exists', error.message, { hint: 'The same or a newer version is installed. Install again with Replace (force) to overwrite it.' });
        }
        throw error;
      });
      await addToLibrary(ctx.platform, driver.text);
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
    description: 'Removes an installed driver from the device (bundled drivers stay); a code package\'s module and stored values go with it. Refused while a configuration uses it.',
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
    description: 'Opens a driver JSON file or a code package (.czpkg) from disk, to check, test and install it.',
    input: Empty,
    needs: 'none',
    mcp: false,
    readOnly: true,
    run: async (ctx) => {
      const text = await ctx.platform.files.open('.json,.czpkg,application/json');
      if (text === null) return { opened: false as const };
      // A damaged package is refused here, not after the person clicked Check.
      if (isBundleText(text)) await readBundle(text);
      return { opened: true as const, json: text, ...driverHeader(text) };
    },
    summarize: (_input, result) => (result.opened ? `${result.id} ${result.version}` : 'cancelled'),
    describe: (_input, result, names) => (result.opened ? names.type(`drv:${result.id}`) : 'cancelled'),
  }),

  exportFile: defineCommand({
    name: 'drivers.export',
    title: 'Export a driver file',
    description: 'Saves a driver as <id>.json, ready to contribute to the drivers/ folder of the repository; a code package as <id>.czpkg.',
    input: z.object({ id: DriverId }),
    needs: 'none',
    // A save dialog is for the person at the screen; an AI reads the file with drivers_get and writes it itself.
    mcp: false,
    run: async (ctx, input) => {
      const text = getSession() ? await deviceDriverFile(ctx.platform, input.id) : (await readLibrary(ctx.platform))[input.id];
      if (!text) throw new AppError('not_found', `No driver "${input.id}"`);
      if (isBundleText(text)) {
        await ctx.platform.files.save(`${input.id}.czpkg`, text);
        return { file: `${input.id}.czpkg` };
      }
      const pretty = JSON.stringify(JSON.parse(text), null, 2) + '\n';
      await ctx.platform.files.save(`${input.id}.json`, pretty);
      return { file: `${input.id}.json` };
    },
    summarize: (_input, result) => result.file,
    describe: (_input, result) => result.file,
  }),

  refreshUse: defineCommand({
    name: 'drivers.refresh_use',
    title: 'Refresh what code blocks use',
    description: 'Reads the module states again, with what each code block used over the last 10 s (the Expert inspector).',
    input: Empty,
    needs: 'device',
    mcp: false,
    readOnly: true,
    run: async () => {
      await requireSession().refreshStatus();
      return {};
    },
  }),
};

/**
 * The file to export for an installed driver: its JSON, or for a code package the library's bundle of exactly that
 * build, else a bundle made from the device's manifest and module (without sources: this computer has none).
 */
async function deviceDriverFile(platform: Parameters<typeof readLibrary>[0], id: string): Promise<string> {
  const text = await readDriver(id);
  const manifest = manifestObject(text);
  if (!isPackageManifest(manifest)) return text;
  const sha256 = String((manifest.code as { wasm_sha256?: unknown }).wasm_sha256 ?? '');
  const stored = await libraryPackageBySha(platform, id, sha256);
  if (stored) return (await readLibrary(platform))[id]!;
  const { bytes } = await requireSession().fetchBytes('drv.read', { id, part: 'wasm' }, DriverReadResult);
  return writeBundle({ manifest: text, files: {}, wasm: bytes });
}

/** A library package's files as a build takes them. */
async function libraryFiles(platform: Parameters<typeof readLibrary>[0], id: string): Promise<Record<string, string>> {
  const bundle = await libraryPackage(platform, id);
  if (!bundle) throw new AppError('not_found', `No code package "${id}" in the library`);
  return { 'driver.json': bundle.manifest, ...bundle.files };
}

function idOf(manifest: string | undefined): string | undefined {
  try {
    const id = (JSON.parse(manifest ?? '') as { id?: unknown }).id;
    return typeof id === 'string' ? id : undefined;
  } catch {
    return undefined;
  }
}

/** Shapes a test run like a driver's `tests` entry (PLAN §5.3.4): init transcript, first poll, expected outputs. */
function toTestVector(result: z.output<typeof DriverTestResult>): Record<string, unknown> {
  const transcript = (phase: string, poll?: number) =>
    result.trace
      .filter((t) => t.phase === phase && (poll === undefined || t.poll === poll))
      .flatMap(transcriptLines);
  const safe = transcript('safe');
  return {
    name: 'recorded on device',
    init: transcript('init'),
    poll: transcript('poll', 0),
    expect: expectOf(result.polls[0]?.outputs ?? {}),
    // An actuator's test ends with its safe bytes: the phase every actuator needs a vector for.
    ...(safe.length ? { safe } : {}),
  };
}

/** Code logic: one step over all polls of the run (M23 contract §2.7), expecting the last poll's outputs. */
function toLogicVector(result: z.output<typeof DriverTestResult>, periodMs: number, input: { params?: unknown; inputs?: unknown }): Record<string, unknown> {
  const last = result.polls[result.polls.length - 1]?.outputs ?? {};
  return {
    name: 'recorded on device',
    ...(input.params ? { params: input.params } : {}),
    steps: [{ ...(input.inputs ? { inputs: input.inputs } : {}), after_ms: periodMs * result.polls.length, expect: expectOf(last) }],
  };
}

/** Numbers get a tolerance; bools, text and null (= no valid value) must match exactly. */
function expectOf(outputs: Record<string, unknown>): Record<string, unknown> {
  return Object.fromEntries(Object.entries(outputs).map(([port, value]) => [port, typeof value === 'number' ? [value, tolerance(value)] : value]));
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
