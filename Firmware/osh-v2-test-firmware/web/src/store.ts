import { useSyncExternalStore } from 'react';
import type {
  BkStatus, BtnName, CmdSource, DevEntry, DevMsg, DevType, Hello, ScanResult, StepRow, Tel, TestInfo, TestState,
} from './proto';
import { DEV_TYPES } from './catalog';

export type ConnState = 'connecting' | 'open' | 'closed';

/** One step of a run. In a check run, `test` is the sub-test the step belongs to. */
export type TestResult = 'pass' | 'fail' | 'incomplete';
export interface RunStep { key: string; test: string; step: string; st: TestState; msg?: string }
export interface Run {
  run: string;
  name: string;
  st: TestState;          // run | ask | done
  pass?: boolean;         // set with "done"
  verdict?: 'PASS' | 'FAIL' | 'INCOMPLETE';
  askId?: number;
  askKind?: import('./proto').AskKind;
  askDo?: string;
  askExpect?: string;
  askWhere?: string[];
  msg?: string;
  ask?: string;
  askStep?: string;
  askTest?: string;
  wait?: string | null;   // ask completes by itself on hardware input
  steps: RunStep[];
  /** Check run: verdict of every sub-test that sent its own "done", in order of completion. */
  subs?: Record<string, import('./proto').Verdict>;
  started: number;
  ended?: number;
}

export type LogKind = 'cmd' | 'evt' | 'fw' | 'test';
export type LogLevel = 'info' | 'ok' | 'warn' | 'err' | 'pending';
export interface LogEntry {
  seq: number;
  ts: number;
  kind: LogKind;
  src: CmdSource | 'evt' | 'fw' | 'test';
  text: string;
  res?: string;
  lvl: LogLevel;
  detail?: string;
}

export interface UartFrame { ts: number; dir: 'rx' | 'tx'; hex: string; dec?: Record<string, unknown> }
export interface Toast { id: number; lvl: 'warn' | 'err' | 'ok'; text: string }

export interface State {
  conn: ConnState;
  mock: boolean;
  failedConnects: number;
  bk: BkStatus;
  hello: Hello | null;
  boardCfg: Record<string, unknown> | null;
  tel: Tel | null;
  dev: Record<string, DevMsg>;
  devList: DevEntry[];
  devTypes: DevType[];
  tests: TestInfo[];
  runs: Record<string, Run>;
  lastResult: Record<string, TestResult>;
  log: LogEntry[];
  btnCount: Record<BtnName, number>;
  uart: UartFrame[];
  toasts: Toast[];
  scan: ScanResult | null;
  stepsRun: { st: 'run' | 'done'; rows: StepRow[] } | null;
}

const initial: State = {
  conn: 'connecting',
  mock: false,
  failedConnects: 0,
  bk: { link: 'none' },
  hello: null,
  boardCfg: null,
  tel: null,
  dev: {},
  devList: [],
  devTypes: DEV_TYPES,
  tests: [],
  runs: {},
  lastResult: {},
  log: [],
  btnCount: { trig: 0, plus: 0, minus: 0, boot: 0 },
  uart: [],
  toasts: [],
  scan: null,
  stepsRun: null,
};

let state: State = initial;
const subs = new Set<() => void>();
let scheduled = false;

function notify() {
  if (scheduled) return;
  scheduled = true;
  requestAnimationFrame(() => {
    scheduled = false;
    subs.forEach((f) => f());
  });
}

export const getState = () => state;

export function setState(patch: Partial<State> | ((s: State) => Partial<State>)) {
  const p = typeof patch === 'function' ? patch(state) : patch;
  state = { ...state, ...p };
  notify();
}

function subscribe(f: () => void) {
  subs.add(f);
  return () => subs.delete(f);
}

/** Select a slice. The selector must return an existing reference or a primitive. */
export function useStore<T>(sel: (s: State) => T): T {
  return useSyncExternalStore(subscribe, () => sel(state));
}

// ---------- log ----------

const LOG_MAX = 600;
let seq = 1;

export function addLog(e: Omit<LogEntry, 'seq' | 'ts'> & { ts?: number }): number {
  const entry: LogEntry = { ts: Date.now(), ...e, seq: seq++ };
  setState((s) => ({ log: s.log.length >= LOG_MAX ? [...s.log.slice(-LOG_MAX + 1), entry] : [...s.log, entry] }));
  return entry.seq;
}

export function patchLog(seqNo: number, patch: Partial<LogEntry>) {
  setState((s) => ({ log: s.log.map((e) => (e.seq === seqNo ? { ...e, ...patch } : e)) }));
}

// ---------- toasts ----------

let toastId = 1;
export function toast(lvl: Toast['lvl'], text: string) {
  const id = toastId++;
  setState((s) => ({ toasts: [...s.toasts.slice(-3), { id, lvl, text }] }));
  setTimeout(() => setState((s) => ({ toasts: s.toasts.filter((t) => t.id !== id) })), lvl === 'err' ? 7000 : 4500);
}

export function resetBoardState() {
  setState({ hello: null, tel: null, dev: {}, devList: [], scan: null, uart: [], boardCfg: null });
}
