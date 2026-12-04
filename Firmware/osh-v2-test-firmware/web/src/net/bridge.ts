// Wires the Client to the store: message dispatch, init on link, logging, cmd() helper.
import { Client, wsTransport } from './client';
import type {
  BkMsg, BkStatus, CmdLogMsg, DevEntry, DevMsg, EvtMsg, Hello, LogMsg, Request, Response, ScanResult, SnapshotMsg, StepsMsg, Tel, TestInfo, TestMsg, TestStepResult,
} from '../proto';
import { addLog, getState, patchLog, resetBoardState, setState, toast, type Run, type TestResult } from '../store';
import { normalizeTypes, parseAddr } from '../catalog';
import { pushSample } from '../history';

// ---------- formatting for the log ----------

export function reqText(req: Request): string {
  const args = Object.entries(req)
    .filter(([k]) => k !== 'id' && k !== 'cmd')
    .map(([k, v]) => `${k}=${typeof v === 'object' ? JSON.stringify(v) : String(v)}`);
  return [req.cmd, ...args].join(' ');
}

function resText(res: Response): string {
  if (!res.ok) return res.err ?? 'Fehler';
  const w = res.warn?.length ? ` · ${res.warn.join('; ')}` : '';
  if (res.data === undefined || res.data === null) return 'ok' + w;
  const d = JSON.stringify(res.data);
  return (d.length > 140 ? d.slice(0, 140) + '…' : d) + w;
}

// ---------- own requests ----------

/** Request without its id, to recognise our own requests in the shared `cmdlog` (the backend strips the id). */
const reqKey = (req: Request) => {
  const { id: _id, ...rest } = req;
  return JSON.stringify(rest);
};

const ownReqs = new Map<number, { key: string; ts: number; seq: number; echoed?: boolean }>();

const client = new Client({
  state(s) {
    setState((st) => ({
      conn: s,
      failedConnects: s === 'closed' ? st.failedConnects + 1 : s === 'open' ? 0 : st.failedConnects,
    }));
    if (s === 'open') void onBackendOpen();
  },
  push: (m) => onPush(m),
  request(req) {
    const seq = addLog({ kind: 'cmd', src: 'ui', text: reqText(req), lvl: 'pending' });
    ownReqs.set(req.id!, { key: reqKey(req), ts: Date.now(), seq });
    if (ownReqs.size > 200) ownReqs.delete(ownReqs.keys().next().value!);
  },
  response(req, res) {
    const own = ownReqs.get(req.id!);
    if (!own) return;
    patchLog(own.seq, { res: resText(res), lvl: !res.ok ? 'err' : res.warn?.length ? 'warn' : 'ok' });
  },
});

export function startLive() {
  setState({ mock: false });
  const proto = location.protocol === 'https:' ? 'wss:' : 'ws:';
  client.use(wsTransport(`${proto}//${location.host}/ws`));
}

export async function startMock() {
  const { mockTransport } = await import('../mock/sim');
  setState({ mock: true, bk: { link: 'none' } });
  resetBoardState();
  client.use(mockTransport());
}

// ---------- commands ----------

export interface CmdOpts { quiet?: boolean; timeout?: number }

/** Send a request. Errors and warnings are shown as toasts unless quiet. */
export async function cmd<T = unknown>(name: string, args: Record<string, unknown> = {}, opts: CmdOpts = {}): Promise<Response<T>> {
  const res = await client.send<T>({ cmd: name, ...args }, opts.timeout);
  if (!opts.quiet) {
    if (!res.ok) toast('err', `${name}: ${res.err ?? 'Fehler'}`);
    else if (res.warn?.length) toast('warn', res.warn.join(' · '));
  }
  return res;
}

export const estop = () => cmd('estop');

export async function runScan() {
  const r = await cmd<unknown>('i2c.scan', {}, { timeout: 15000 });
  const scan = r.ok ? normalizeScan(r.data) : null;
  if (scan) setState({ scan });
  return { ...r, data: scan ?? undefined } as Response<ScanResult>;
}

/** Firmware sends `mux: {addr, "0": [...], ...}`; split the mux address off. */
export function normalizeScan(raw: unknown): ScanResult | null {
  if (!raw || typeof raw !== 'object') return null;
  const d = raw as Record<string, unknown>;
  const out: ScanResult = { root: Array.isArray(d.root) ? (d.root as unknown[]).map(parseAddr) : [] };
  if (d.bus && typeof d.bus === 'object') out.bus = d.bus as ScanResult['bus'];
  if (d.mux && typeof d.mux === 'object') {
    const mux: Record<string, number[]> = {};
    for (const [k, v] of Object.entries(d.mux as Record<string, unknown>)) {
      if (k === 'addr') out.muxAddr = parseAddr(v);
      else if (Array.isArray(v)) mux[k] = v.map(parseAddr);
    }
    out.mux = mux;
  }
  return out;
}

/** Device entry as the firmware expects it: root bus is mux -1. */
export const devToWire = (d: Pick<DevEntry, 'id' | 'type' | 'addr' | 'mux' | 'name'>) =>
  ({ id: d.id, type: d.type, addr: d.addr, mux: d.mux ?? -1, name: d.name });

/** Remember the name of a run we started, so its messages are grouped correctly. */
export function claimRun(run: unknown, name: string) {
  if (run === undefined || run === null) return;
  const key = String(run);
  setState((s) => {
    const prev = s.runs[key];
    if (prev && prev.name === name) return {};
    const r: Run = prev ? (name === 'check' && prev.name !== 'check' ? asCheck(prev) : { ...prev, name }) : { run: key, name, st: 'run', steps: [], started: Date.now() };
    return { runs: { ...s.runs, [key]: r } };
  });
}

/** `bk.abort`. A single test that is aborted sends no "done"; end it locally. */
export async function abortRun() {
  const r = await cmd('bk.abort');
  setTimeout(() => {
    setState((s) => {
      const open = Object.values(s.runs).filter((x) => !x.ended);
      if (!open.length) return {};
      const runs = { ...s.runs };
      for (const x of open) runs[x.run] = { ...x, st: 'done', pass: false, ended: Date.now(), ask: undefined, msg: 'abgebrochen', steps: closeOpen(x.steps) };
      return { runs };
    });
  }, 1500);
  return r;
}

async function onBackendOpen() {
  const res = await cmd<BkStatus>('bk.status', {}, { quiet: true });
  if (res.ok && res.data) applyBk(res.data);
}

function applyBk(b: Partial<BkStatus>) {
  const prev = getState().bk.link;
  setState((s) => ({ bk: { ...s.bk, ...b }, ...(b.hello ? { hello: b.hello } : {}) }));
  const now = getState().bk.link;
  if (now !== 'none' && prev === 'none') void initBoard();
  if (now === 'none' && prev !== 'none') resetBoardState();
}

export async function initBoard() {
  const [hello, types, tests, st] = await Promise.all([
    cmd<Hello>('hello', {}, { quiet: true }),
    cmd<unknown>('dev.types', {}, { quiet: true }),
    cmd<unknown>('bk.tests', {}, { quiet: true }),
    cmd<Record<string, unknown>>('state', {}, { quiet: true }),
  ]);
  const typesRaw = types.ok ? unwrap(types.data, 'types') : null;
  setState((s) => ({
    hello: hello.ok ? hello.data ?? null : s.hello,
    devTypes: normalizeTypes(typesRaw),
    tests: normalizeTests(tests.ok ? tests.data : null),
  }));
  if (st.ok && st.data) {
    const d = st.data;
    if (d.tel && typeof d.tel === 'object') onTel(d.tel as Tel);
    setState({ boardCfg: (d.cfg ?? d.config ?? null) as Record<string, unknown> | null });
  }
  await refreshDevList();
}

/** `dev.list` / `dev.set` answer `{devices: [...]}`, `dev.types` `{types: [...]}`; plain arrays are accepted too. */
function unwrap(raw: unknown, key: string): unknown {
  return raw && typeof raw === 'object' && !Array.isArray(raw) ? (raw as Record<string, unknown>)[key] : raw;
}

export async function refreshDevList() {
  const res = await cmd<unknown>('dev.list', {}, { quiet: true });
  if (res.ok) setState({ devList: normalizeDevList(res.data) });
  return res;
}

/** Re-read the test list (device tests depend on the selection). */
export async function refreshTests() {
  const res = await cmd<unknown>('bk.tests', {}, { quiet: true });
  if (res.ok) setState({ tests: normalizeTests(res.data) });
}

export function normalizeDevList(raw: unknown): DevEntry[] {
  const list = unwrap(raw, 'devices');
  if (!Array.isArray(list)) return [];
  return list.map((d: Record<string, unknown>) => ({
    id: String(d.id),
    type: String(d.type),
    addr: parseAddr(d.addr),
    mux: d.mux === null || d.mux === undefined || d.mux === '' || Number(d.mux) < 0 ? null : Number(d.mux),
    name: String(d.name || d.type),
    st: d.st as DevEntry['st'],
  }));
}

function normalizeTests(raw: unknown): TestInfo[] {
  if (!Array.isArray(raw)) return [];
  const strs = (v: unknown): string[] | undefined => (Array.isArray(v) ? v.map(String) : undefined);
  return raw.map((t) => (typeof t === 'string' ? { name: t } : {
    name: String(t.name), label: t.label ?? t.title, needs: t.needs,
    about: typeof t.about === 'string' ? t.about : undefined, prep: strs(t.prep), steps: strs(t.steps), where: strs(t.where),
  }));
}

// ---------- pushed messages ----------

function onPush(m: Record<string, unknown>) {
  switch (m.t) {
    case 'tel': return onTel(m as unknown as Tel);
    case 'dev': return onDev(m as unknown as DevMsg);
    case 'evt': return onEvt(m as unknown as EvtMsg);
    case 'log': {
      const l = m as unknown as LogMsg;
      addLog({ kind: 'fw', src: 'fw', text: l.msg, lvl: l.lvl === 'e' ? 'err' : l.lvl === 'w' ? 'warn' : 'info' });
      return;
    }
    case 'bk': {
      const { t: _t, ...b } = m as unknown as BkMsg;
      return applyBk(b);
    }
    case 'test': return onTest(m as unknown as TestMsg);
    case 'steps': {
      const st = m as unknown as StepsMsg;
      setState({ stepsRun: { st: st.st, rows: Array.isArray(st.rows) ? st.rows : [] } });
      return;
    }
    case 'cmdlog': return onCmdLog(m as unknown as CmdLogMsg);
    case 'snapshot': return onSnapshot(m as unknown as SnapshotMsg);
  }
}

function onSnapshot(m: SnapshotMsg) {
  if (m.tel) onTel(m.tel);
  const devs = normalizeDevList(m.devices);
  setState((s) => ({
    devList: devs.length || s.devList.length ? devs : s.devList,
    dev: m.dev && typeof m.dev === 'object' ? { ...s.dev, ...m.dev } : s.dev,
  }));
  if (getState().log.length === 0 && Array.isArray(m.events)) {
    for (const e of m.events.slice(-30)) {
      const ts = typeof e.ts === 'number' ? msTs(e.ts) : undefined;
      if (e.t === 'log') addLog({ kind: 'fw', src: 'fw', text: String(e.msg), lvl: e.lvl === 'e' ? 'err' : e.lvl === 'w' ? 'warn' : 'info', ts });
      else if (e.t === 'evt') addLog({ kind: 'evt', src: 'evt', text: evtText(e as EvtMsg), lvl: 'info', ts });
    }
  }
  if (m.status) applyBk(m.status);
}

/** The backend stamps with Unix seconds. */
const msTs = (ts: number) => (ts < 1e12 ? Math.round(ts * 1000) : ts);

function evtText(e: EvtMsg) {
  const { t: _t, src, ts: _ts, ...rest } = e;
  return `${src} ${Object.entries(rest).map(([k, v]) => `${k}=${typeof v === 'object' ? JSON.stringify(v) : v}`).join(' ')}`;
}

function onTel(tel: Tel) {
  setState(tel.btn_n ? { tel, btnCount: tel.btn_n } : { tel });
  pushSample('tel', {
    v: tel.bat?.v, i: tel.bat?.i, p: tel.bat?.p,
    ntc: tel.temp?.ntc, ina: tel.temp?.ina, chip: tel.temp?.chip,
    rpm: tel.tacho?.rpm,
  });
}

function onDev(d: DevMsg) {
  setState((s) => {
    const prev = s.devList.find((e) => e.id === d.id);
    return {
      dev: { ...s.dev, [d.id]: d },
      devList: prev && prev.st !== d.st ? s.devList.map((e) => (e.id === d.id ? { ...e, st: d.st } : e)) : s.devList,
    };
  });
  const nums: Record<string, number | null> = {};
  for (const [k, v] of Object.entries(d.v ?? {})) if (typeof v === 'number') nums[k] = v;
  pushSample('dev:' + d.id, nums);
}

function onEvt(e: EvtMsg) {
  if (e.src === 'uart') {
    setState((s) => ({ uart: [...s.uart.slice(-79), { ts: Date.now(), dir: e.dir ?? 'rx', hex: e.hex ?? '', dec: e.dec }] }));
    return;
  }
  if (e.src === 'btn' && e.name && e.down) {
    const name = e.name as keyof ReturnType<typeof getState>['btnCount'];
    setState((s) => ({ btnCount: { ...s.btnCount, [name]: typeof e.n === 'number' ? e.n : s.btnCount[name] + 1 } }));
  }
  if (e.src === 'dev') void refreshDevList();
  const text = evtText(e);
  const lvl = e.src === 'flt' || e.src === 'safety' ? 'warn' : 'info';
  addLog({ kind: 'evt', src: 'evt', text, lvl });
  if (e.src === 'flt' && e.down !== false) toast('err', `Fault ${e.name ?? ''}`.trim());
  if (e.src === 'safety') toast('warn', `Schutz: ${e.name ?? text}`);
}

/**
 * Test messages. A run is one `bk.test` or `bk.check`. In a check run the messages carry the sub-test name and
 * every sub-test ends with its own "done"; only the final "done" named "check" ends the run.
 * A run whose messages carry more than one name is a check, also when another client started it.
 */
function onTest(m: TestMsg) {
  const key = String(m.run);
  setState((s) => {
    let run: Run = s.runs[key] ? { ...s.runs[key] } : { run: key, name: m.name, st: 'run', steps: [], started: Date.now() };
    const lastResult = { ...s.lastResult };
    if (m.name && m.name !== run.name && run.name !== 'check') {
      // second test name in the same run: it is a check (the first sub-test's "done" may have ended it)
      run = asCheck(run);
    }
    const sub = m.name && m.name !== run.name ? m.name : null;
    const test = sub ?? run.name;
    if (m.st === 'done') {
      if (sub) {
        lastResult[sub] = (m.verdict === 'INCOMPLETE' ? 'incomplete' : m.pass ? 'pass' : 'fail');
        run.subs = { ...run.subs, [sub]: m.verdict ?? (m.pass ? 'PASS' : 'FAIL') };
      } else {
        run.st = 'done';
        run.pass = !!m.pass;
        run.verdict = m.verdict ?? (m.pass ? 'PASS' : 'FAIL');
        run.ended = Date.now();
        run.ask = run.askStep = run.askTest = run.wait = undefined;
        run.msg = m.msg ?? run.msg;
        if (Array.isArray(m.steps)) run.steps = mergeDoneSteps(run, m.steps);
        run.steps = closeOpen(run.steps);
        lastResult[run.name] = (m.verdict === 'INCOMPLETE' ? 'incomplete' : m.pass ? 'pass' : 'fail');
        if (run.name === 'check') Object.assign(lastResult, groupResults(run), lastResultFromSubs(s.lastResult, lastResult, run));
      }
    } else if (m.step) {
      const k = `${test}\u0000${m.step}`;
      const step = { key: k, test, step: m.step, st: m.st, msg: m.msg || undefined };
      const idx = run.steps.findIndex((x) => x.key === k);
      run.steps = idx >= 0 ? run.steps.map((x, i) => (i === idx ? step : x)) : [...run.steps, step];
      if (m.st === 'ask') {
        if (run.askStep !== undefined) {
          // a new question replaces an unresolved one (e.g. a "prep" question the backend does not report as a step)
          const askKey = `${run.askTest}\u0000${run.askStep}`;
          if (askKey !== k) run.steps = run.steps.filter((x) => !(x.key === askKey && x.st === 'ask'));
        }
        run.st = 'ask';
        run.ask = m.ask || m.msg || m.step;
        run.askStep = m.step;
        run.askTest = test;
        run.wait = m.wait ?? null;
        run.askId = m.ask_id;
        run.askKind = m.kind ?? (m.wait ? 'action' : 'confirm');
        run.askDo = m.do ?? undefined;
        run.askExpect = m.expect ?? undefined;
        run.askWhere = m.where ?? [];
      } else {
        // any further message for this run means the open question is settled; drop a question step nobody resolved
        if (run.askStep !== undefined) {
          const askKey = `${run.askTest}\u0000${run.askStep}`;
          if (askKey !== k) run.steps = run.steps.filter((x) => !(x.key === askKey && x.st === 'ask'));
        }
        run.ask = run.askStep = run.askTest = run.wait = undefined;
        run.askId = undefined;
        run.askKind = run.askDo = run.askExpect = undefined;
        run.askWhere = undefined;
        if (run.st !== 'done') run.st = 'run';
      }
    } else if (m.st === 'ask') {
      run.st = 'ask';
      run.ask = m.ask ?? m.msg;
      run.wait = m.wait ?? null;
    } else if (m.st === 'run') {
      run.msg = m.msg ?? run.msg;
    }
    return { runs: { ...s.runs, [key]: run }, lastResult };
  });
  if (m.st !== 'run') {
    addLog({
      kind: 'test', src: 'test',
      text: `${m.name}${m.step ? ' · ' + m.step : ''}: ${m.st === 'done' ? (m.verdict === 'INCOMPLETE' ? 'UNVOLLSTÄNDIG' : m.verdict ?? (m.pass ? 'PASS' : 'FAIL')) : m.st}${m.st === 'ask' && m.ask ? ' · ' + m.ask : m.msg ? ' · ' + m.msg : ''}`,
      lvl: m.st === 'pass' || (m.st === 'done' && m.pass) ? 'ok' : m.st === 'done' && m.verdict === 'INCOMPLETE' ? 'warn' : m.st === 'fail' || m.st === 'done' ? 'err' : m.st === 'ask' || m.st === 'skip' ? 'warn' : 'info',
    });
  }
}

/**
 * The operator answered: close the question at once (the backend may work for seconds before its next message).
 * A "prep" step is never reported by the backend, so it is settled here; other steps wait for the backend's verdict.
 */
export function markAnswered(runId: string, askId: number | undefined, ok: boolean) {
  setState((s) => {
    const run = s.runs[runId];
    if (!run || run.askId !== askId || run.askStep === undefined) return {};
    const key = `${run.askTest}\u0000${run.askStep}`;
    const prep = run.askKind === 'prep';
    const steps = run.steps.map((x) => (x.key !== key ? x : prep ? { ...x, st: ok ? 'pass' as const : 'skip' as const, msg: ok ? 'bereit' : 'übersprungen' } : { ...x, st: 'run' as const }));
    return {
      runs: {
        ...s.runs,
        [runId]: { ...run, steps, st: 'run', ask: undefined, askStep: undefined, askTest: undefined, wait: undefined, askId: undefined, askKind: undefined, askDo: undefined, askExpect: undefined, askWhere: undefined },
      },
    };
  });
}

/** A run first seen under its first sub-test's name turns out to be a check: keep that sub-test's result, reopen the run. */
function asCheck(run: Run): Run {
  const subs = { ...run.subs };
  if (run.ended && run.verdict) subs[run.name] = run.verdict;
  return { ...run, name: 'check', subs, st: run.st === 'done' ? 'run' : run.st, ended: undefined, pass: undefined, verdict: undefined };
}

/** Steps still running or asking when the run ends were cut off (abort). */
function closeOpen(steps: Run['steps']): Run['steps'] {
  return steps.some((x) => x.st === 'run' || x.st === 'ask')
    ? steps.map((x) => (x.st === 'run' || x.st === 'ask' ? { ...x, st: 'skip', msg: x.msg ?? 'abgebrochen' } : x))
    : steps;
}

function mergeDoneSteps(run: Run, steps: TestStepResult[]): Run['steps'] {
  if (!steps.length || run.steps.length) return run.steps; // live steps already known
  return steps.map((x, i) => {
    const test = x.test ?? (x.name && x.step ? x.name : run.name);
    const step = x.step ?? x.name ?? `#${i + 1}`;
    const st = x.st ?? (x.pass === undefined ? 'skip' : x.pass ? 'pass' : 'fail');
    return { key: `${test}\u0000${step}`, test, step, st, msg: x.msg || undefined };
  });
}

/** Per sub-test result of a check run: fail if any step failed, else incomplete if any was skipped, else pass. */
/** Sub-test results reported with their own "done" (and verdict) during this run win over step grouping. */
function lastResultFromSubs(_before: Record<string, TestResult>, now: Record<string, TestResult>, run: Run): Record<string, TestResult> {
  const out: Record<string, TestResult> = {};
  for (const t of new Set(run.steps.map((x) => x.test))) if (t !== run.name && now[t]) out[t] = now[t];
  return out;
}

function groupResults(run: Run): Record<string, TestResult> {
  const out: Record<string, TestResult> = {};
  const rank: Record<TestResult, number> = { pass: 0, incomplete: 1, fail: 2 };
  for (const s of run.steps) {
    if (s.test === run.name) continue;
    const r: TestResult | null = s.st === 'fail' ? 'fail' : s.st === 'skip' ? 'incomplete' : s.st === 'pass' ? 'pass' : null;
    if (r && (out[s.test] === undefined || rank[r] > rank[out[s.test]])) out[s.test] = r;
  }
  return out;
}

function onCmdLog(m: CmdLogMsg) {
  if (!m.req) return;
  // Our own requests come back as src "ui" (without our id); they are already in the log.
  if (m.src === 'ui') {
    const key = reqKey(m.req);
    const now = Date.now();
    for (const own of ownReqs.values()) {
      if (!own.echoed && own.key === key && now - own.ts < 30000) {
        own.echoed = true;
        return;
      }
    }
  }
  const res = m.res;
  addLog({
    kind: 'cmd', src: m.src, text: reqText(m.req), ts: typeof m.ts === 'number' ? msTs(m.ts) : undefined,
    res: res ? resText(res) : undefined,
    lvl: !res ? 'info' : !res.ok ? 'err' : res.warn?.length ? 'warn' : 'ok',
  });
}
