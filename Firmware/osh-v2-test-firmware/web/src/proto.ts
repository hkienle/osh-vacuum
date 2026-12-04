// Protocol definitions, see ../PROTOCOL.md. Everything the board or backend sends is typed here.

export type Link = 'usb' | 'ble' | 'sim' | 'none';
export type SwName = '3v3ext' | '5vext' | 'mot' | 'brush' | 'stat';
export type StatMode = 'off' | 'on' | 'blink';
export type MotMode = 'off' | 'pwm' | 'servo' | 'uart' | 'xiaomi';
export type XiaomiLevel = 'off' | 'eco' | 'mid' | 'boost';
export type NtcState = 'ok' | 'open' | 'short' | 'off';
export type DevState = 'ok' | 'missing' | 'wrong' | 'conflict' | 'init' | 'off';
export type TestState = 'run' | 'ask' | 'pass' | 'fail' | 'skip' | 'done';
export type CmdSource = 'ui' | 'cli' | 'mcp' | 'test' | 'bk';
export type BtnName = 'trig' | 'plus' | 'minus' | 'boot';

// ---------- Telemetry ----------

export interface Tel {
  t: 'tel';
  ms: number;
  bat: {
    v: number | null; i: number | null; p: number | null; ah: number | null; wh: number | null;
    src: 'usb' | 'bat'; cells: number; cell: number | null; soc: number | null;
    vmin: number | null; vmax: number | null; imax: number | null;
  };
  temp: { ntc: number | null; ntc_r: number | null; ntc_st: NtcState; ina: number | null; chip: number | null };
  sw: { '3v3ext': boolean; '5vext': boolean; mot: boolean; brush: boolean; stat: StatMode };
  brush_pwm: { hz: number; duty: number } | null;
  flt: boolean;
  flt_n: number;
  btn: Record<BtnName, boolean>;
  tacho: { rpm: number; hz: number; ppr: number };
  motsig: {
    mode: MotMode; freq: number; duty: number; us: number; hz: number; baud: number; fmt: string;
    level: XiaomiLevel; rx: number; tx: number; err: number;
  };
  safety: { ocp: boolean; link: boolean; ocp_a: number };
  ws: { n: number; bright: number };
  i2c: { hz: number; err: number; ina?: boolean };
  vac: { on: boolean; run: boolean; stage: number; phase?: VacPhase };
  btn_n?: Record<BtnName, number>;
  usb?: boolean;
  ble?: boolean;
}

export type VacPhase = 'idle' | 'arming' | 'run' | 'stopping';

export interface DevMsg { t: 'dev'; id: string; st: DevState; v: Record<string, unknown> }

export interface EvtMsg {
  t: 'evt';
  src: 'btn' | 'flt' | 'safety' | 'uart' | 'dev' | 'vac';
  name?: string;
  down?: boolean;
  n?: number;
  dir?: 'rx' | 'tx';
  hex?: string;
  dec?: Record<string, unknown>;
  [k: string]: unknown;
}

export interface LogMsg { t: 'log'; lvl: 'i' | 'w' | 'e'; msg: string; ts?: number }

export interface BkMsg extends BkStatus { t: 'bk' }

/** First message on every WebSocket connection. */
export interface SnapshotMsg { t: 'snapshot'; status: BkStatus; tel: Tel | null; devices: unknown; dev: Record<string, DevMsg>; events: (EvtMsg | LogMsg)[] }

export type AskKind = 'confirm' | 'prep' | 'action' | 'measure';
export type Verdict = 'PASS' | 'FAIL' | 'INCOMPLETE';

export interface TestMsg {
  t: 'test';
  run: number | string;
  name: string;
  step?: string | null;
  st: TestState;
  msg?: string;
  ask?: string;
  wait?: 'btn' | string | null; // step completes by itself on hardware input
  kind?: AskKind;               // confirm | prep | action | measure
  do?: string | null;           // what the operator has to do
  expect?: string | null;       // what should be seen / measured
  where?: string[];             // board refs to highlight
  pass?: boolean;               // with st "done"
  verdict?: Verdict;            // with st "done": PASS | FAIL | INCOMPLETE (skipped or aborted)
  ask_id?: number;              // with st "ask": must be sent back in bk.answer
  steps?: TestStepResult[];     // with st "done"
}

/** Entry of `steps` in a "done" message; shape tolerated loosely. */
export interface TestStepResult { test?: string; name?: string; step?: string; st?: TestState; pass?: boolean; msg?: string }

export interface StepsMsg { t: 'steps'; st: 'run' | 'done'; rows: StepRow[] }

export interface CmdLogMsg { t: 'cmdlog'; src: CmdSource; req: Request; res?: Response; ts?: number }

export type Push = Tel | DevMsg | EvtMsg | LogMsg | BkMsg | TestMsg | StepsMsg | CmdLogMsg | SnapshotMsg;

// ---------- Requests / responses ----------

export interface Request { id?: number; cmd: string; [arg: string]: unknown }

export interface Response<T = unknown> { id: number; ok: boolean; data?: T; warn?: string[]; err?: string }

export function isResponse(m: unknown): m is Response {
  return typeof m === 'object' && m !== null && 'id' in m && 'ok' in m && !('t' in m);
}

// ---------- Command payloads ----------

export interface Hello {
  fw: string; board: string; mac: string; flash_mb: number; psram_mb: number; chip_rev: number;
  reset: string; uptime_ms: number; name: string;
}

export interface BkStatus {
  link: Link; port?: string | null; ble_name?: string | null; rssi?: number | null; clients?: number;
  name?: string | null; want?: string | null; error?: string; hello?: Hello | null;
}

export interface BleDevice { name: string; addr: string; rssi: number }

export type DevGroup = 'sensor' | 'display' | 'input' | 'led' | 'bus';

export interface DevType {
  type: string;
  name: string;
  group: DevGroup;
  addr: number;    // default address
  addrs: number[]; // possible addresses
}

export interface DevEntry { id: string; type: string; addr: number; mux: number | null; name: string; st?: DevState }

/** `i2c.scan`, normalized: `mux` holds only channel lists "0".."3" (the firmware also sends `mux.addr`). */
export interface ScanResult { root: number[]; mux?: Record<string, number[]>; muxAddr?: number; bus?: { sda: number; scl: number } }

export interface TestInfo {
  name: string; label?: string; needs?: 'bat' | 'usb' | 'any';
  about?: string; prep?: string[]; steps?: string[]; where?: string[];
}

export interface VacCfg {
  trig: 'hold' | 'toggle';
  out: 'pwm' | 'servo' | 'xiaomi';
  stages: (number | string)[];
  brush: boolean;
  uv: number;
  ot: number;
  ws: boolean;
}

export interface StepRow { set: string; i: number | null; p: number | null; rpm: number | null; v?: number | null }

// Reserved I2C addresses
export const INA_ADDR = 0x45;
