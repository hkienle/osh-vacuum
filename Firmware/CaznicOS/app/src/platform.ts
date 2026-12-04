/**
 * The seam between the shared app and a shell (web browser or Tauri desktop).
 *
 * A shell builds one `Platform` and passes it to `mountApp()`. Everything above this interface is identical in both
 * shells; everything below it (byte transports, flashing, file dialogs, the MCP host) is shell specific.
 */

/** Kinds of byte transport a device can be reached over. */
export type TransportKind = 'usb' | 'ble' | 'sim';

/** A bidirectional byte stream to one device. Carries bytes only; framing and protocol live in the app. */
export interface Transport {
  readonly info: { kind: TransportKind; label: string };
  open(): Promise<void>;
  close(): Promise<void>;
  write(bytes: Uint8Array): Promise<void>;
  /** Registers the receiver for incoming bytes. Only one receiver is supported. */
  onData(cb: (bytes: Uint8Array) => void): void;
  /** Called once when the stream ends, for whatever reason (unplugged, out of range, closed). */
  onClose(cb: (reason?: string) => void): void;
}

/** A device the desktop shell found and can list in the app (the browser uses its own chooser instead). */
export interface DeviceHint {
  id: string;
  label: string;
  detail?: string;
  /** Signal strength for BLE, in dBm. */
  rssi?: number;
}

/** Availability of a transport in this shell, with a human-readable reason when unavailable. */
export interface Availability {
  ok: boolean;
  reason?: string;
}

/** Creates transports of one kind. */
export interface TransportProvider {
  id: TransportKind;
  availability(): Availability;
  /** Web: opens the browser's chooser (needs a user gesture). Desktop: opens the hinted device. */
  pick(hint?: DeviceHint): Promise<Transport | null>;
  /** Desktop only: devices to show in the app's own list. */
  list?(): Promise<DeviceHint[]>;
}

/** Progress of a flashing run. `fraction` is 0..1 within the current `stage`. */
export interface FlashProgress {
  stage: 'connect' | 'detect' | 'erase' | 'write' | 'verify' | 'reset' | 'done';
  fraction: number;
  message?: string;
}

/** One image to write. `file` is relative to the manifest; flashers refuse an image whose SHA-256 differs. */
export interface FirmwarePart {
  file: string;
  offset: number;
  size?: number;
  sha256?: string;
}

/** The images for one flash size: its own bootloader and partition table, the shared app (PLAN §3.6). */
export interface FirmwareLayout {
  flashMb: number;
  /** Images in flash order. */
  parts: FirmwarePart[];
}

/** The firmware the shell ships: firmware/manifest.json, written by tools/copy-firmware.mjs (PLAN §7.8). */
export interface FirmwareManifest {
  version: string;
  chip: string;
  /** Largest first. A flasher writes the largest layout that fits the flash it detects. */
  layouts: FirmwareLayout[];
}

/** Writes the bundled firmware to an ESP32-S3. */
export interface Flasher {
  availability(): Availability;
  manifest(): Promise<FirmwareManifest | null>;
  /** `erase` wipes the whole flash (configurations included); otherwise the storage partition is kept. */
  flash(opts: { erase: boolean; hint?: DeviceHint }, onProgress: (p: FlashProgress) => void): Promise<void>;
}

/** Desktop only: hosts the MCP server and forwards tool calls to the App API. */
export interface McpHost {
  /** Address clients connect to, e.g. http://127.0.0.1:47821/mcp. */
  url(): Promise<string>;
  /** One row per known MCP client: what to copy, how Connect works and what the client already has. */
  clients(): Promise<McpClientSetup[]>;
  /** Connects a client: opens its install link or Claude's install dialog, or runs its own `mcp add`. */
  install(clientId: string): Promise<{ ok: boolean; message: string }>;
  /** Subscribes to connection changes (an MCP client attached or detached). */
  onStatus(cb: (status: McpStatus) => void): void;
}

export interface McpStatus {
  running: boolean;
  clients: number;
  lastCallAt?: number;
}

export interface McpClientSetup {
  id: string;
  name: string;
  /** Text to copy (a command or a config snippet). */
  snippet: string;
  /** Present when Connect works: Claude's install dialog, an install link the client confirms, or its own command. */
  install?: 'extension' | 'link' | 'cli';
  note?: string;
  /**
   * What the client already has under CaznicOS's name: this app (`connected`), another copy of CaznicOS or the
   * earlier address (`outdated`), or another server of the same name (`foreign`). Absent when it has nothing.
   */
  state?: 'connected' | 'outdated' | 'foreign';
}

/** Everything a shell provides. */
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

export interface Platform {
  kind: 'web' | 'desktop';
  /** Compiles a code package (desktop only). Absent where building is not available. */
  buildDriver?: (files: PackageFiles) => Promise<DriverBuild>;
  version: string;
  transports: TransportProvider[];
  flasher: Flasher | null;
  mcp: McpHost | null;
  files: {
    save(name: string, text: string): Promise<void>;
    /** Returns the file's text, or null when the user cancelled. */
    open(accept: string): Promise<string | null>;
  };
  prefs: {
    get<T>(key: string): Promise<T | undefined>;
    set(key: string, value: unknown): Promise<void>;
  };
  /** Opens an external link (browser tab or system browser). */
  openExternal(url: string): void;
}
