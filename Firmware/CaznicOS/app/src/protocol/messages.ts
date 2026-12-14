/**
 * Wire types of the CaznicOS link protocol (docs/PROTOCOL.md, PLAN §6) as zod schemas.
 *
 * Everything the device sends is parsed through these schemas, so a firmware that drifts from the protocol produces a
 * clear error instead of undefined behaviour deep inside the UI. Schemas are lenient about unknown fields (additive
 * protocol changes must not break older apps).
 */
import { z } from 'zod';

// ---------------------------------------------------------------------------------------------------------------------
// Values

/** A port value on the wire: number, bool, colour "#RRGGBB", text, or null for "invalid". */
export const PortValue = z.union([z.number(), z.boolean(), z.string(), z.null()]);
export type PortValue = z.infer<typeof PortValue>;

export const PortType = z.enum(['num', 'bool', 'color', 'text']);
export type PortType = z.infer<typeof PortType>;

// ---------------------------------------------------------------------------------------------------------------------
// Catalog (node type descriptors)

/** Shown only while a parameter has this value (or one of these values). */
export const ShowIf = z.object({
  param: z.string(),
  is: z.union([z.number(), z.string(), z.boolean(), z.array(z.union([z.number(), z.string()]))]),
});
export type ShowIf = z.infer<typeof ShowIf>;

/** A name by a parameter's value, for the values where it differs from the port's `name`. */
export const PortNames = z.object({ param: z.string(), by: z.record(z.string(), z.string()) });
export type PortNames = z.infer<typeof PortNames>;

export const PortDesc = z.looseObject({
  id: z.string(),
  name: z.string(),
  type: PortType,
  unit: z.string().optional(),
  range: z.tuple([z.number(), z.number()]).optional(),
  decimals: z.number().int().optional(),
  default: z.union([z.number(), z.boolean(), z.string()]).optional(),
  /** Id of the parameter that holds the value used while the input is unconnected. */
  param: z.string().optional(),
  pulse: z.boolean().optional(),
  widget: z.string().optional(),
  info: z.string().optional(),
  /** Raw or technical value (sensor axes, bit masks): shown in Simple mode only while a link uses it. */
  expert: z.boolean().optional(),
  /** Shown only while a parameter has this value, or while a link uses it (the slots of the screens a display shows). */
  show_if: ShowIf.optional(),
  /** Named by a parameter's value (a display slot is "Value" on one screen type and "Label" on another). */
  names: PortNames.optional(),
  /** Collecting input: consecutive inputs with the same group name are drawn as one input that takes several wires. */
  group: z.string().optional(),
});
export type PortDesc = z.infer<typeof PortDesc>;

export const ParamType = z.enum(['num', 'bool', 'enum', 'color', 'text', 'num_list', 'addr', 'expr']);
export type ParamType = z.infer<typeof ParamType>;

export const ParamScalar = z.union([z.number(), z.boolean(), z.string()]);
export const ParamValue = z.union([ParamScalar, z.array(z.number())]);
export type ParamValue = z.infer<typeof ParamValue>;

export const ParamDesc = z.looseObject({
  id: z.string(),
  name: z.string(),
  type: ParamType,
  default: ParamValue.optional(),
  min: z.number().optional(),
  max: z.number().optional(),
  step: z.number().optional(),
  unit: z.string().optional(),
  options: z.array(z.object({ v: z.union([z.number(), z.string()]), label: z.string() })).optional(),
  info: z.string().optional(),
  setting: z.boolean().optional(),
  /** A fact about the vacuum (motor signal, LED count): its value comes from the device's hardware profile. */
  hardware: z.boolean().optional(),
  expert: z.boolean().optional(),
  rebuild: z.boolean().optional(),
  live: z.boolean().optional(),
  show_if: ShowIf.optional(),
  max_len: z.number().int().optional(),
  /** Its range, step and unit are the values of these parameters of the node (the dashboard slider). */
  range_from: z
    .object({ min: z.string().optional(), max: z.string().optional(), step: z.string().optional(), unit: z.string().optional() })
    .optional(),
  /** Its values 0, 1, … pick the entries of this comma-separated text parameter (the dashboard choice). */
  labels_from: z.string().optional(),
});
export type ParamDesc = z.infer<typeof ParamDesc>;

/** `custom`: code logic, a code package without a bus (M23 contract §2.9). */
export const NodeCategory = z.enum(['input', 'output', 'device', 'logic', 'custom', 'math', 'time', 'color_text', 'constant']);
export type NodeCategory = z.infer<typeof NodeCategory>;

/** Where a code package runs: WAMR on the device ("wasm"), or compiled into the firmware ("native"). */
export const CodeBackend = z.enum(['wasm', 'native']);
export type CodeBackend = z.infer<typeof CodeBackend>;

/** A code package's module (M23 contract §2.9); `bytes` 0 and `sha256` "" for a native one. */
export const DriverCode = z.looseObject({
  abi: z.number().int(),
  backend: CodeBackend,
  bytes: z.number().int().default(0),
  sha256: z.string().default(''),
  period_ms: z.number().optional(),
});
export type DriverCode = z.infer<typeof DriverCode>;

export const DriverInfo = z.looseObject({
  id: z.string(),
  version: z.string(),
  /** The driver's category ("sensor", "actuator" …); "logic" for code logic. */
  kind: z.string(),
  vendor: z.string().optional(),
  links: z.looseObject({ product: z.string().optional(), datasheet: z.string().optional() }).optional(),
  /** Exactly one of i2c (a Qwiic module), spi or uart (a module on J40). */
  i2c: z
    .looseObject({
      addr: z.array(z.string()),
      aux: z.array(z.string()).optional(),
      current_ma: z.number().optional(),
    })
    .optional(),
  spi: z
    .looseObject({
      hz: z.number().optional(),
      mode: z.number().optional(),
      cs: z.enum(['io10', 'io2']).optional(),
      /** "io2": IO2 is the D/C line (displays); the chip select is IO10. */
      dc: z.string().optional(),
      current_ma: z.number().optional(),
    })
    .optional(),
  uart: z
    .looseObject({
      baud: z.number(),
      format: z.string().optional(),
      rs485: z.boolean().optional(),
      current_ma: z.number().optional(),
    })
    .optional(),
  display: z.object({ width: z.number(), height: z.number() }).optional(),
  /** An actuator (proposal §2.5): what it moves; the device holds it with its safe bytes. */
  actuator: z.looseObject({ moves: z.string() }).optional(),
  /** Sends bytes to its module: a J40 driver that sends, or any code package with a bus (code is opaque). */
  commands: z.boolean().optional(),
  /** A code package: it runs its own code (custom block). */
  code: DriverCode.optional(),
});
export type DriverInfo = z.infer<typeof DriverInfo>;

export const NodeTypeDescriptor = z.looseObject({
  type: z.string(),
  rev: z.number().int(),
  name: z.string(),
  category: NodeCategory,
  summary: z.string(),
  info: z.string().optional(),
  /** More words the block search finds it by (English and German). */
  search: z.array(z.string()).optional(),
  expert: z.boolean().optional(),
  /** A unit delay (Previous value, Remember): a feedback loop through it is allowed. */
  breaks_loops: z.boolean().optional(),
  source: z.enum(['native', 'driver']),
  driver: DriverInfo.optional(),
  inputs: z.array(PortDesc),
  outputs: z.array(PortDesc),
  params: z.array(ParamDesc),
  resources: z.array(z.string()),
  dashboard: z.object({ widget: z.string(), ports: z.record(z.string(), z.string()).optional() }).optional(),
  wide: z.boolean().optional(),
});
export type NodeTypeDescriptor = z.infer<typeof NodeTypeDescriptor>;

export const Catalog = z.array(NodeTypeDescriptor);
export type Catalog = z.infer<typeof Catalog>;

// ---------------------------------------------------------------------------------------------------------------------
// Configuration documents (PLAN §4.7)

export const ConfigNode = z.looseObject({
  id: z.string(),
  type: z.string(),
  params: z.record(z.string(), ParamValue).optional(),
  /** Canvas position and label; the firmware and the schema allow a `ui` without position (then 0, 0). */
  ui: z
    .looseObject({ x: z.number().default(0), y: z.number().default(0), label: z.string().optional() })
    .optional(),
});
export type ConfigNode = z.infer<typeof ConfigNode>;

/** A link: ["<node>.<output port>", "<node>.<input port>"]. */
export const ConfigLink = z.tuple([z.string(), z.string()]);
export type ConfigLink = z.infer<typeof ConfigLink>;

/** Unknown keys of a pin are kept (CONFIG-FORMAT.md), like everywhere else in the document. */
export const SettingPin = z.looseObject({ node: z.string(), param: z.string(), label: z.string().optional() });
export type SettingPin = z.infer<typeof SettingPin>;

export const ConfigDoc = z.looseObject({
  caznic: z.number().int(),
  id: z.string(),
  name: z.string(),
  note: z.string().optional(),
  i2c: z.looseObject({ speed: z.number().optional(), mux: z.union([z.string(), z.number(), z.null()]).optional() }).optional(),
  nodes: z.array(ConfigNode),
  links: z.array(ConfigLink),
  settings: z.array(SettingPin).optional(),
  /** The device menu (PLUS + MINUS held 2 s): false turns it off; `display` names the display it opens on (default: the first). */
  menu: z.union([z.literal(false), z.looseObject({ display: z.string().optional() })]).optional(),
});
export type ConfigDoc = z.infer<typeof ConfigDoc>;

// ---------------------------------------------------------------------------------------------------------------------
// Problems and errors

export const Problem = z.looseObject({
  rule: z.string(),
  severity: z.enum(['error', 'warning']).default('error'),
  node: z.string().optional(),
  port: z.string().optional(),
  param: z.string().optional(),
  msg: z.string(),
});
export type Problem = z.infer<typeof Problem>;

export const WireError = z.looseObject({
  code: z.string(),
  msg: z.string(),
  /** A problem list for invalid_graph / invalid_driver, an object for i2c (PROTOCOL.md). */
  details: z.unknown().optional(),
});
export type WireError = z.infer<typeof WireError>;

// ---------------------------------------------------------------------------------------------------------------------
// Responses of individual commands

/** The code VM's budget per call of a drv_* function: [instructions, milliseconds inside imports]. */
export const CodeBudgets = z.record(z.string(), z.tuple([z.number(), z.number()]));
export type CodeBudgets = z.infer<typeof CodeBudgets>;

/** What one drv_* function used: the most over the runs measured. */
export const CodeUse = z.record(z.string(), z.looseObject({ insns: z.number(), host_ms: z.number() }));
export type CodeUse = z.infer<typeof CodeUse>;

export const HelloResult = z.looseObject({
  proto: z.number().int(),
  fw: z.string(),
  build: z.string().optional(),
  board: z.string(),
  name: z.string(),
  mac: z.string().optional(),
  caps: z.array(z.string()).default([]),
  cfg_formats: z.array(z.number().int()).default([1]),
  drv_caps: z.number().int().default(1),
  catalog_hash: z.string(),
  limits: z.record(z.string(), z.number()).default({}),
  safe_mode: z.boolean().default(false),
  boot_note: z.string().nullish(),
  control: z.boolean().default(false),
  /** With "code" in caps: the code VM's ABI and its budgets per drv_* function. */
  code: z.looseObject({ abi: z.number().int(), budgets: CodeBudgets.default({}) }).optional(),
});
export type HelloResult = z.infer<typeof HelloResult>;

export const XferHandle = z.looseObject({
  x: z.union([z.number(), z.string()]),
  size: z.number().int(),
  crc: z.string(),
});
export type XferHandle = z.infer<typeof XferHandle>;

/**
 * `xfer.put`: the slot and its chunk size. `have`: the device already holds these bytes (same SHA-256, size and CRC),
 * so the slot is complete and no `xfer.data` is sent.
 */
export const PutResult = z.looseObject({ x: z.union([z.number(), z.string()]), chunk: z.number().int().positive(), have: z.boolean().optional() });
export type PutResult = z.infer<typeof PutResult>;

/** `drv.read`: the staged manifest, or with `part: "wasm"` the module and its SHA-256. */
export const DriverReadResult = XferHandle.extend({ sha256: z.string().optional() });
export type DriverReadResult = z.infer<typeof DriverReadResult>;

export const ConfigListItem = z.looseObject({
  id: z.string(),
  name: z.string(),
  note: z.string().optional(),
  size: z.number().optional(),
  crc: z.string().optional(),
  builtin: z.boolean().optional(),
});
export type ConfigListItem = z.infer<typeof ConfigListItem>;

/** `truncated`: more configurations than fit one line; the rest are not listed. */
export const ConfigList = z.looseObject({ active: z.string().nullable(), items: z.array(ConfigListItem), truncated: z.boolean().default(false) });
export type ConfigList = z.infer<typeof ConfigList>;

export const GraphGetResult = XferHandle.extend({ g: z.number().int(), preview: z.boolean() });

export const GraphLoadResult = z.looseObject({
  g: z.number().int().optional(),
  problems: z.array(Problem).default([]),
  /** Set values that no longer fit the stored configuration (`cfg.write`, `cfg.save`), keyed "<node>.<param>". */
  dropped: z.array(z.string()).default([]),
});

/** Set values (proposal §5.2): what a person changed while using the vacuum, keyed "<node>.<param>". */
export const SetValues = z.record(z.string(), ParamValue);
export type SetValues = z.infer<typeof SetValues>;

/** `values.get` / `values.set` / `values.reset`: `cfg` is the configuration they belong to (null: none runs). */
export const ValuesResult = z.looseObject({ cfg: z.string().nullish(), values: SetValues });
export type ValuesResult = z.infer<typeof ValuesResult>;

/** `hw.get` / `hw.set`: the hardware profile, keyed "<type>.<param>". */
export const HardwareResult = z.looseObject({
  params: z.record(z.string(), ParamValue),
  g: z.number().int().optional(),
  problems: z.array(Problem).default([]),
});
export type HardwareResult = z.infer<typeof HardwareResult>;

export const NodeState = z.enum(['ok', 'init', 'missing', 'error', 'overrun', 'disarmed']);
export type NodeState = z.infer<typeof NodeState>;

/**
 * A node's error. Code nodes add `trap` (its code crashed), `budget` (it ran out of instructions or import time) and
 * `stopped` (the device gave up after three of those in a row).
 */
export const NodeError = z.looseObject({ seq: z.string().optional(), op: z.string().optional(), code: z.string(), msg: z.string() });
export type NodeError = z.infer<typeof NodeError>;

export const NodeStatus = z.looseObject({
  id: z.string(),
  state: NodeState,
  err: NodeError.optional(),
  period_ms: z.number().optional(),
  resources: z.array(z.string()).default([]),
  /** Code nodes: the most a poll or write used over the last 10 s. */
  code: z.looseObject({ insns: z.number(), host_ms: z.number(), backend: CodeBackend.optional() }).optional(),
});
export type NodeStatus = z.infer<typeof NodeStatus>;

export const GraphStatus = z.looseObject({ g: z.number().int(), nodes: z.array(NodeStatus) });

export const SubSetResult = z.looseObject({ g: z.number().int(), map: z.array(z.string()) });

export const DeviceSettings = z.looseObject({
  name: z.string(),
  protect: z.looseObject({
    current_a: z.number(),
    /** Firmware before the peak limit sends neither: its current limit cut at once. */
    peak_a: z.number().optional(),
    peak_ms: z.number().optional(),
    cells: z.union([z.literal('auto'), z.number()]),
    cell_min_v: z.number(),
    ntc_max_c: z.number(),
  }),
  power: z.looseObject({ sleep_after_min: z.number() }),
  ble: z.looseObject({ mode: z.string() }),
});
export type DeviceSettings = z.infer<typeof DeviceSettings>;

export const SysGetResult = DeviceSettings.extend({
  chip: z.looseObject({}).optional(),
  flash_mb: z.number().optional(),
  psram_mb: z.number().optional(),
  reset_reason: z.string().optional(),
  storage: z.looseObject({ total: z.number(), used: z.number() }).optional(),
});
export type SysGetResult = z.infer<typeof SysGetResult>;

export const I2cScanResult = z.looseObject({
  bus: z.looseObject({ sda: z.boolean(), scl: z.boolean() }).optional(),
  /** The multiplexer the scan looked behind: the configured one, or one it found (`configured: false`). */
  mux: z.looseObject({ addr: z.union([z.string(), z.number()]), configured: z.boolean() }).nullish(),
  found: z.array(
    z.looseObject({
      addr: z.union([z.string(), z.number()]),
      mux_ch: z.number().nullish(),
      used_by: z.string().nullish(),
      matches: z.array(z.string()).default([]),
    }),
  ),
  /** More devices answered than fit one line; the rest are not listed. */
  truncated: z.boolean().default(false),
});
export type I2cScanResult = z.infer<typeof I2cScanResult>;

export const DriverListItem = z.looseObject({
  id: z.string(),
  version: z.string(),
  name: z.string(),
  category: z.string(),
  source: z.enum(['bundled', 'installed']),
  in_use: z.boolean().default(false),
  /** A code package: where it runs, and its module's size (wasm). */
  code: CodeBackend.optional(),
  bytes: z.number().optional(),
});
export type DriverListItem = z.infer<typeof DriverListItem>;

/** `path` is left out for problems of the whole file (the firmware sends empty fields not at all). */
export const DriverProblem = z.looseObject({ path: z.string().default(''), col: z.number().optional(), msg: z.string() });
export const DriverCheckResult = z.looseObject({
  ok: z.boolean(),
  problems: z.array(DriverProblem).default([]),
  tests: z.array(z.looseObject({ name: z.string(), pass: z.boolean(), msg: z.string().optional() })).default([]),
  /** More problems or test results than fit one line; the first ones are listed. */
  truncated: z.boolean().default(false),
  /** A code package: its module, its exports and the most each function used over the test vectors. */
  code: z
    .looseObject({ bytes: z.number(), sha256: z.string(), exports: z.array(z.string()).default([]), use: CodeUse.default({}) })
    .optional(),
});
export type DriverCheckResult = z.infer<typeof DriverCheckResult>;

export const BusTrace = z.looseObject({
  /** "safe": an actuator's safe bytes (and its drv_safe) at the end of a test. */
  phase: z.enum(['detect', 'init', 'poll', 'write', 'safe']).optional(),
  /** 0-based poll index, for phase "poll". */
  poll: z.number().int().optional(),
  /** Aux address, only when not the driver's main address. */
  at: z.string().optional(),
  /** SPI with a D/C line: its level (0 command, 1 data). */
  dc: z.number().optional(),
  w: z.string().optional(),
  /** SPI full duplex: sent while r came in. */
  x: z.string().optional(),
  r: z.string().optional(),
  /** UART: bytes sent, bytes received (fewer than asked on a timeout), stale bytes dropped. */
  tx: z.string().optional(),
  rx: z.string().optional(),
  flush: z.boolean().optional(),
  ms: z.number().optional(),
  err: z.string().optional(),
});
export const DriverTestResult = z.looseObject({
  detect: z.unknown().optional(),
  init: z.looseObject({ ok: z.boolean(), err: z.unknown().optional() }),
  polls: z.array(z.looseObject({ outputs: z.record(z.string(), PortValue), ms: z.number().optional() })).default([]),
  trace: z.array(BusTrace).default([]),
  /** A code package: where it ran, what each function used, and its log lines (at most 16; the rest counted). */
  code: z
    .looseObject({
      backend: CodeBackend,
      use: CodeUse.default({}),
      log: z.array(z.string()).default([]),
      log_dropped: z.number().default(0),
    })
    .optional(),
});
export type DriverTestResult = z.infer<typeof DriverTestResult>;

// ---------------------------------------------------------------------------------------------------------------------
// Unsolicited frames (device → app)

export const SafetyInfo = z.looseObject({
  state: z.string(),
  faults: z.array(z.string()).default([]),
  armed: z.boolean().default(false),
  stopped: z.boolean().default(false),
});
export type SafetyInfo = z.infer<typeof SafetyInfo>;

export const SysFrame = z.looseObject({
  t: z.literal('sys'),
  ms: z.number(),
  cfg: z.string().nullish(),
  preview: z.boolean().default(false),
  safety: SafetyInfo,
  motor: z.string().default('off'),
  rails: z.record(z.string(), z.boolean()).default({}),
  bat: z
    .looseObject({
      v: z.number().nullable(),
      i: z.number().nullable(),
      src: z.string().optional(),
      /** Estimated charge in % on battery; null until the cell count is known. Older firmware sends neither. */
      soc: z.number().nullable().optional(),
      cells: z.number().optional(),
    })
    .optional(),
  temp: z.record(z.string(), z.number().nullable()).optional(),
  tick_us: z.number().optional(),
  tick_max_us: z.number().optional(),
  i2c_err: z.number().optional(),
});
export type SysFrame = z.infer<typeof SysFrame>;

export const ValFrame = z.looseObject({
  t: z.literal('val'),
  g: z.number().int(),
  ms: z.number().optional(),
  o: z.number().int().optional(),
  v: z.array(PortValue),
});
export type ValFrame = z.infer<typeof ValFrame>;

export const LedFrame = z.looseObject({ t: z.literal('led'), px: z.string() });
export type LedFrame = z.infer<typeof LedFrame>;

/** What a monochrome display shows (services/screens.h, scrViewToJson): a screen, the device menu or a note. */
export const ScreenViewFrame = z.looseObject({
  on: z.boolean(),
  scale: z.number().optional(),
  mode: z.enum(['screen', 'menu', 'note']),
  note: z.string().optional(),
  screen: z
    .looseObject({
      type: z.string(),
      slots: z.array(z.string()).optional(),
      bar: z.number().nullish(),
      labels: z.string().optional(),
      icon: z.string().optional(),
      decimals: z.number().optional(),
      trend: z.array(z.number().nullable()).optional(),
    })
    .optional(),
  menu: z.looseObject({ cursor: z.number(), editing: z.boolean(), rows: z.array(z.tuple([z.string(), z.string()])) }).optional(),
});

/**
 * A display mirror: monochrome displays send `ui`, what they show (drawn by the app with the device's own code);
 * pixel displays (the RGB matrix) `w` and `px` (RRGGBB each). Earlier firmware sent `lines` and `bar`.
 */
export const DispFrame = z.looseObject({
  t: z.literal('disp'),
  node: z.string(),
  ui: ScreenViewFrame.optional(),
  lines: z.array(z.string()).optional(),
  bar: z.number().nullish(),
  w: z.number().int().positive().optional(),
  px: z.string().optional(),
});
export type DispFrame = z.infer<typeof DispFrame>;

export const EvtFrame = z.looseObject({ t: z.literal('evt'), k: z.string() });
export type EvtFrame = z.infer<typeof EvtFrame> & Record<string, unknown>;

export const ResponseFrame = z.looseObject({
  /** The request number, echoed. */
  req: z.number(),
  ok: z.boolean(),
  r: z.unknown().optional(),
  err: WireError.optional(),
});
export type ResponseFrame = z.infer<typeof ResponseFrame>;

/** Any frame the device may send. */
export type DeviceFrame = ResponseFrame | SysFrame | ValFrame | LedFrame | DispFrame | EvtFrame;
