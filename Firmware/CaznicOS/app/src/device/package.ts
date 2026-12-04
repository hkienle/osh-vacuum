/**
 * Code packages (M23 contract §2.6): the `.czpkg` bundle that carries a custom block between the SDK, the app and
 * people (its driver.json, its sources and its WebAssembly module), and the facts the app shows about one.
 *
 * The format is pinned, and the SDK (`sdk/src/bundle.mjs`) reads and writes the same files:
 *
 *   { "czpkg": 1, "id": "…", "manifest": "<driver.json text>", "files": { "src/a.c": "…" },
 *     "wasm": "<base64>", "sha256": "<hex SHA-256 of the wasm>" }
 */
import { fromBase64, toBase64, utf8 } from '../protocol/codec';
import { AppError } from '../protocol/errors';
import { formatAddr, parseAddr } from '../model/catalog';

/** Bytes of one module (kVmWasmMax). */
export const WASM_MAX = 196_608;
/** Files of one bundle, and the UTF-8 bytes of their texts together. */
export const FILES_MAX = 64;
export const TEXT_MAX = 512 * 1024;
/** Bytes of a manifest (the device's cap for manifests). */
export const MANIFEST_MAX = 16_384;

/** Sources, the generated cz_ports.h, licences and read-mes; nothing else travels in a bundle. */
const FILE_NAME = /^(src\/[A-Za-z0-9_.-]+\.(c|h)|LICENSE[A-Za-z0-9_.-]*|README[A-Za-z0-9_.-]*)$/;
const PACKAGE_ID = /^[a-z][a-z0-9_]{1,23}$/;
const SHA256 = /^[0-9a-f]{64}$/;

/** A code package, read from or about to become a bundle. */
export interface PackageBundle {
  id: string;
  /** driver.json, verbatim. */
  manifest: string;
  /** Files by path relative to the package, sorted. */
  files: Record<string, string>;
  wasm: Uint8Array;
  /** Lower-case hex SHA-256 of `wasm`. */
  sha256: string;
}

export type PackageBus = 'i2c' | 'spi' | 'uart' | 'none';

/** What the app says about a package before anything runs (install dialog, library, inspector). */
export interface PackageHeader {
  id: string;
  version: string;
  name: string;
  bus: PackageBus;
  /** I2C addresses ("0x40"), empty for other buses. */
  addr: string[];
  /** An actuator: what it moves. */
  moves?: string;
  /** Size of the module. */
  bytes: number;
  sha256: string;
}

/** Lower-case hex SHA-256, by WebCrypto (Node 22, browsers in a secure context, the desktop webviews). */
export async function sha256Hex(bytes: Uint8Array): Promise<string> {
  // A copy: digest wants a plain ArrayBuffer view, and a subarray would hash the whole underlying buffer otherwise.
  const digest = await crypto.subtle.digest('SHA-256', bytes.slice());
  return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, '0')).join('');
}

/** True for text that looks like a bundle (a JSON object with "czpkg"), before any rule is checked. */
export function isBundleText(text: string): boolean {
  if (!/^\s*\{/.test(text)) return false;
  try {
    const raw = JSON.parse(text) as unknown;
    return isObject(raw) && 'czpkg' in raw;
  } catch {
    return false;
  }
}

/** Reads a bundle and checks every rule of §2.6, the hashes included; throws `invalid_driver` naming the rule. */
export async function readBundle(text: string): Promise<PackageBundle> {
  const bundle = parseBundle(text);
  await checkHash(bundle);
  return bundle;
}

/**
 * Writes a bundle: the manifest verbatim, the files sorted by path, the module as Base64 and its SHA-256. The manifest
 * must already name that hash in `code.wasm_sha256` (the build sets it).
 */
export async function writeBundle(pkg: { manifest: string; files: Record<string, string>; wasm: Uint8Array }): Promise<string> {
  const files = Object.fromEntries(Object.keys(pkg.files).sort().map((path) => [path, pkg.files[path]!]));
  const id = String(manifestObject(pkg.manifest).id ?? '');
  const bundle: PackageBundle = { id, manifest: pkg.manifest, files, wasm: pkg.wasm, sha256: await sha256Hex(pkg.wasm) };
  checkRules(bundle);
  await checkHash(bundle);
  const out = { czpkg: 1, id: bundle.id, manifest: bundle.manifest, files: bundle.files, wasm: toBase64(bundle.wasm), sha256: bundle.sha256 };
  return JSON.stringify(out, null, 2) + '\n';
}

/**
 * Parses a bundle and checks its rules except the module's hash (that needs WebCrypto, so it is async): enough for a
 * library list or a header. Throws `invalid_driver`.
 */
export function parseBundle(text: string): PackageBundle {
  let raw: unknown;
  try {
    raw = JSON.parse(text);
  } catch (error) {
    throw invalid(`Not valid JSON: ${(error as Error).message}`);
  }
  if (!isObject(raw) || raw.czpkg !== 1) throw invalid('Not a package file: "czpkg" must be 1');
  const { id, manifest, files, wasm, sha256 } = raw;
  if (typeof id !== 'string' || typeof manifest !== 'string' || typeof wasm !== 'string' || typeof sha256 !== 'string') {
    throw invalid('A package file needs "id", "manifest", "wasm" and "sha256" as text');
  }
  if (!isObject(files) || Object.values(files).some((v) => typeof v !== 'string')) throw invalid('"files" must map paths to text');
  let bytes: Uint8Array;
  try {
    bytes = fromBase64(wasm);
  } catch {
    throw invalid('"wasm" is not Base64');
  }
  const bundle: PackageBundle = { id, manifest, files: files as Record<string, string>, wasm: bytes, sha256 };
  checkRules(bundle);
  return bundle;
}

/** The header of a bundle: names, bus, addresses, what it moves, and its module. */
export function packageHeader(bundle: Pick<PackageBundle, 'manifest' | 'wasm' | 'sha256'>): PackageHeader {
  const m = manifestObject(bundle.manifest);
  const bus = (['i2c', 'spi', 'uart', 'none'] as const).find((b) => b === m.bus) ?? manifestBus(m);
  const i2c = m.i2c as { addr?: unknown } | undefined;
  const addr = bus === 'i2c' && Array.isArray(i2c?.addr) ? i2c.addr.map((a) => formatAddr(parseAddr(a))) : [];
  const moves = (m.actuator as { moves?: unknown } | undefined)?.moves;
  return {
    id: String(m.id),
    version: typeof m.version === 'string' ? m.version : '',
    name: typeof m.name === 'string' ? m.name : String(m.id),
    bus,
    addr,
    ...(typeof moves === 'string' ? { moves } : {}),
    bytes: bundle.wasm.length,
    sha256: bundle.sha256,
  };
}

/** The manifest of a package as an object; throws `invalid_driver` when it is not a JSON object. */
export function manifestObject(manifest: string): Record<string, unknown> {
  let raw: unknown;
  try {
    raw = JSON.parse(manifest);
  } catch (error) {
    throw invalid(`The manifest is not valid JSON: ${(error as Error).message}`);
  }
  if (!isObject(raw)) throw invalid('The manifest must be a JSON object');
  return raw;
}

/** True for a manifest of a code package (it has a `code` block). */
export function isPackageManifest(raw: Record<string, unknown>): boolean {
  return isObject(raw.code);
}

/** "12.3 kB": a module's size for people. */
export function formatBytes(bytes: number): string {
  return bytes < 1024 ? `${bytes} B` : `${(bytes / 1024).toFixed(1)} kB`;
}

/** The first 8 hex digits of a SHA-256: enough to tell two builds apart. */
export function shortSha(sha256: string): string {
  return sha256.slice(0, 8);
}

// ---------------------------------------------------------------------------------------------------------------------

function checkRules(bundle: PackageBundle): void {
  if (!PACKAGE_ID.test(bundle.id)) throw invalid(`"${bundle.id}" is no package id (a–z, 0–9 and _, 2–24 characters, starting with a letter)`);
  if (utf8.encode(bundle.manifest).length > MANIFEST_MAX) throw invalid(`The manifest is larger than ${MANIFEST_MAX} bytes`);
  const m = manifestObject(bundle.manifest);
  if (m.id !== bundle.id) throw invalid(`The manifest's id "${String(m.id)}" is not the package's id "${bundle.id}"`);
  const paths = Object.keys(bundle.files);
  const stray = paths.find((p) => !FILE_NAME.test(p));
  if (stray) throw invalid(`"${stray}" may not be in a package: only src/*.c, src/*.h, LICENSE* and README*`);
  if (paths.length > FILES_MAX) throw invalid(`More than ${FILES_MAX} files`);
  const text = paths.reduce((n, p) => n + utf8.encode(bundle.files[p]!).length, 0);
  if (text > TEXT_MAX) throw invalid(`The files are larger than ${TEXT_MAX / 1024} kB together`);
  if (bundle.wasm.length === 0 || bundle.wasm.length > WASM_MAX) throw invalid(`The module must have 1 to ${WASM_MAX} bytes, not ${bundle.wasm.length}`);
  if (!SHA256.test(bundle.sha256)) throw invalid('"sha256" must be 64 lower-case hex digits');
  const named = (m.code as { wasm_sha256?: unknown } | undefined)?.wasm_sha256;
  if (named !== bundle.sha256) throw invalid('The manifest\'s code.wasm_sha256 is not the package\'s sha256: build the package again');
}

async function checkHash(bundle: PackageBundle): Promise<void> {
  const actual = await sha256Hex(bundle.wasm);
  if (actual !== bundle.sha256) throw invalid(`The module's SHA-256 is ${actual}, not the ${bundle.sha256} the package names: the file is damaged`);
}

/** The bus of a manifest without a valid `bus` key: the object it has. */
function manifestBus(m: Record<string, unknown>): PackageBus {
  return m.spi ? 'spi' : m.uart ? 'uart' : m.i2c ? 'i2c' : 'none';
}

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function invalid(msg: string): AppError {
  return new AppError('invalid_driver', msg);
}
