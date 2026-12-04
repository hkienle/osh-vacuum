// index.d.ts – Types of @caznic/sdk. PackageFiles, BuildDiagnostic and DriverBuild are the same shapes as in
// app/src/platform.ts (M23 contract §2.13), so a build result passes to the app as it is.

/** Files of a code package by path relative to the package ("driver.json", "src/demo.c"). */
export type PackageFiles = Record<string, string>;

/** A compiler message as clang prints it ("src/a.c:12:3: error: …"). */
export interface BuildDiagnostic {
  file: string;
  line?: number;
  col?: number;
  severity: 'error' | 'warning' | 'note';
  msg: string;
}

/** The result of compiling a code package (proposal §1.6). */
export interface DriverBuild {
  ok: boolean;
  /** driver.json with code.wasm_sha256 set to the new module; the input text when !ok. */
  manifest: string;
  /** The generated src/cz_ports.h. */
  portsHeader: string;
  /** The module; absent when !ok. */
  wasm?: Uint8Array;
  /** Lower-case hex SHA-256 of wasm. */
  sha256?: string;
  diagnostics: BuildDiagnostic[];
  /** Compiler output as text. */
  log: string;
  ms: number;
}

export interface BuildOptions {
  /** Download progress of the toolchain's resources on the first build (about 100 MB unpacked, cached afterwards). */
  fetchProgress?: (e: { totalLength: number; doneLength: number }) => void;
}

/**
 * Builds a code package: src/cz_ports.h from driver.json, every src/*.c with clang, the SDK runtime, wasm-ld with
 * compiler-rt, the module rules, and the hash written into driver.json. The toolchain loads on the first call.
 */
export function buildPackage(files: PackageFiles, options?: BuildOptions): Promise<DriverBuild>;

/** Diagnostics from clang and wasm-ld output ("file:line:col: severity: msg" and "tool: severity: msg"). */
export function parseDiagnostics(log: string): BuildDiagnostic[];

/** Compile flags of every module object (contract §2.4), without the include paths. */
export const CFLAGS: readonly string[];
/** Link flags (contract §2.4), without the objects. */
export const LDFLAGS: readonly string[];

/** The text of src/cz_ports.h for a manifest; throws when the manifest cannot give one. */
export function generatePortsHeader(manifest: Record<string, unknown>): string;

/** A package bundle's contents (<id>.czpkg, contract §2.6). */
export interface BundleContents {
  /** driver.json as text. */
  manifest: string;
  /** Sources, LICENSE* and README* by path. */
  files: Record<string, string>;
  wasm: Uint8Array;
}

/** Writes a bundle as JSON text; rejects when it breaks a rule of the format. */
export function packBundle(pkg: BundleContents): Promise<string>;
/** Reads a bundle; rejects when it breaks a rule of the format or the module does not match its hashes. */
export function unpackBundle(text: string): Promise<BundleContents & { id: string; sha256: string }>;

/** Paths a bundle may carry. */
export const BUNDLE_FILE: RegExp;
export const BUNDLE_FILES_MAX: number;
/** Largest total of the bundle's file texts in bytes. */
export const BUNDLE_TEXT_MAX: number;
/** Largest driver.json in bytes. */
export const MANIFEST_MAX: number;

export interface ModuleProblem {
  /** R1–R6 of contract §2.4. */
  rule: string;
  msg: string;
}

export interface ModuleCheck {
  ok: boolean;
  problems: ModuleProblem[];
  /** "cz.<name>" in the module's order. */
  imports: string[];
  /** The exports the VM knows, sorted. */
  exports: string[];
}

/** The module rules R1–R6 (R7, the cz_abi() call, only runs on the device). */
export function checkModule(bytes: Uint8Array): ModuleCheck;

/** The "cz" imports and their wasm types, "params>results" with i = i32, I = i64, f = f32. */
export const IMPORT_TYPES: Readonly<Record<string, string>>;
/** The exports the VM calls and their wasm types. */
export const EXPORT_TYPES: Readonly<Record<string, string>>;
/** Largest module the device takes. */
export const WASM_MAX: number;

/** Lower-case hex SHA-256. */
export function sha256Hex(bytes: Uint8Array): Promise<string>;
