/**
 * A driver file or code package opened from disk (PLAN §5.9): three steps in the order they are meant to be done.
 * Check runs the format checks and the file's test vectors (a driver file needs no hardware, a code package the device
 * or the simulator), Test runs it on the device with a full trace (and offers the trace as a test vector for the
 * file), Install adds the module type to the device. Each step says what it does for this kind of file: a logic block
 * has no bus.
 */
import { useMemo, useState, type ReactNode } from 'react';
import { ClipboardCopy, X } from 'lucide-react';
import s from './device.module.css';
import { act, type OutputOf } from '../../api';
import { useStore } from '../../state/store';
import { toast } from '../../state/toast';
import { busLabel, driverBus, formatAddr, parseAddr, type ModuleBus } from '../../model/catalog';
import type { PortValue } from '../../protocol/messages';
import { useOnline } from '../hooks';
import { Badge, Button, IconButton, Segmented, Select } from '../components';
import { formatPortValue } from '../format';
import { copyText } from '../copy';

export interface DriverFile {
  json: string;
  id: string;
  version: string;
  name: string;
}

type CheckResult = OutputOf<'drivers.validate'>;
type TestResult = OutputOf<'drivers.test'>;
type Step = 'check' | 'test' | 'install';

const ICON = { size: 14, strokeWidth: 1.5 };

export function DriverDraft({ file, onClose }: { file: DriverFile; onClose(): void }) {
  const installed = useStore((st) => st.catalog.drivers.find((d) => d.id === file.id));
  const online = useOnline();
  const [busy, setBusy] = useState<Step | null>(null);
  const [check, setCheck] = useState<CheckResult | null>(null);
  const [test, setTest] = useState<TestResult | null>(null);
  const [addr, setAddr] = useAddress(file.json);
  const bus = useMemo(() => draftBus(file.json), [file.json]);
  const kind = useMemo(() => draftKind(file.json), [file.json]);
  const texts = STEP_TEXT[kind];

  /** Runs one step; a failed step shows its error as a toast and keeps the previous result. */
  const step = async <T,>(name: Step, run: () => Promise<T | undefined>, keep: (result: T) => void) => {
    setBusy(name);
    try {
      const result = await run();
      if (result !== undefined) keep(result);
    } finally {
      setBusy(null);
    }
  };

  const runCheck = () => step('check', () => act('drivers.validate', { json: file.json }), setCheck);
  const where = bus === 'i2c' ? { addr: addr.value } : {};
  const runTest = () => step('test', () => act('drivers.test', { json: file.json, ...where, polls: 3, as_test_vector: true }), setTest);
  const install = () =>
    step('install', () => act('drivers.install', { json: file.json, force: Boolean(installed) }), (result) => {
      toast({ kind: 'success', title: `${file.name} installed`, detail: `Add it as module type ${result.type}.` });
      onClose();
    });

  return (
    <section className={`${s.section} ${s.draft}`} aria-label="Driver file">
      <div className={s.sectionHead}>
        <h3 className="label">Driver file</h3>
        <IconButton label="Close file" icon={<X {...ICON} />} onClick={onClose} />
      </div>
      <div className={s.rowMain}>
        <div className={s.rowTitle}>
          <span className={s.rowName}>{file.name}</span>
          {installed && <Badge>{installed.version === file.version ? 'installed' : `${installed.version} installed`}</Badge>}
        </div>
        <span className={`${s.rowDetail} ${s.mono}`}>
          drv:{file.id} · {file.version}
        </span>
      </div>

      <ol className={s.steps}>
        <DraftStep n={1} title="Check" text={texts.check}>
          <Button size="s" disabled={busy !== null || (kind !== 'driver' && !online)} onClick={() => void runCheck()}>
            {busy === 'check' ? 'Checking…' : 'Check'}
          </Button>
        </DraftStep>
        {check && <CheckReport result={check} />}

        <DraftStep n={2} title="Test" text={texts.test}>
          {bus === 'i2c' ? <AddressPicker addresses={addr.options} value={addr.value} onChange={setAddr} /> : bus === 'none' ? null : <span className={s.mono}>{busLabel(bus)}</span>}
          <Button size="s" disabled={busy !== null || !online || (bus === 'i2c' && !addr.value)} onClick={() => void runTest()}>
            {busy === 'test' ? 'Testing…' : 'Test on device'}
          </Button>
        </DraftStep>
        {test && <TestReport result={test} />}

        <DraftStep n={3} title="Install" text={`Adds module type drv:${file.id} to this device.`}>
          <Button size="s" variant="primary" disabled={busy !== null || !online} onClick={() => void install()}>
            {installed ? 'Replace' : 'Install'}
          </Button>
        </DraftStep>
      </ol>
    </section>
  );
}

function DraftStep({ n, title, text, children }: { n: number; title: string; text: string; children: ReactNode }) {
  return (
    <li className={s.step}>
      <span className={s.stepNum}>{String(n).padStart(2, '0')}</span>
      <div className={s.rowMain}>
        <span className={s.rowName}>{title}</span>
        <span className={s.note}>{text}</span>
      </div>
      <div className={s.actions}>{children}</div>
    </li>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Address

/** The driver's addresses, starting with one the last bus scan found. */
function useAddress(json: string): [{ options: string[]; value: string }, (addr: string) => void] {
  const found = useStore((st) => st.device.bus?.found);
  const options = useMemo(() => driverAddresses(json), [json]);
  const [chosen, setChosen] = useState<string | null>(null);
  const onBus = options.find((a) => found?.some((f) => parseAddr(f.addr) === parseAddr(a)));
  return [{ options, value: chosen ?? onBus ?? options[0] ?? '' }, setChosen];
}

/** The driver file, or the manifest inside a code package (.czpkg); throws when it is not JSON. */
function draftManifest(json: string): Record<string, unknown> {
  const raw = JSON.parse(json) as Record<string, unknown>;
  return typeof raw.czpkg === 'number' && typeof raw.manifest === 'string' ? (JSON.parse(raw.manifest) as Record<string, unknown>) : raw;
}

/** A driver file (sequences), a code package for a module on a bus, or a logic block (code, no bus). */
type DraftKind = 'driver' | 'package' | 'logic';

function draftKind(json: string): DraftKind {
  try {
    const manifest = draftManifest(json);
    if (!manifest.code) return 'driver';
    return driverBus(manifest as Parameters<typeof driverBus>[0]) ? 'package' : 'logic';
  } catch {
    return 'driver';
  }
}

const PACKAGE_CHECK = "Format, the code and the package's own test vectors. Needs the device or the simulator.";
const STEP_TEXT: Record<DraftKind, { check: string; test: string }> = {
  driver: { check: "Format and the file's own test vectors. Needs no hardware.", test: 'Runs it against the part on the bus: init and three polls, with a bus trace.' },
  package: { check: PACKAGE_CHECK, test: 'Runs its code against the part on the bus: init and three polls, with a bus trace and what the code used.' },
  logic: { check: PACKAGE_CHECK, test: 'Runs its code on the device: init and three polls, with what the code used. A logic block uses no bus.' },
};

/** The bus a driver file's module is on (I2C when the file says nothing readable); "none" for code logic. */
function draftBus(json: string): ModuleBus | 'none' {
  try {
    const manifest = draftManifest(json);
    return driverBus(manifest as Parameters<typeof driverBus>[0]) ?? (manifest.code ? 'none' : 'i2c');
  } catch {
    return 'i2c';
  }
}

function driverAddresses(json: string): string[] {
  try {
    const addr = (draftManifest(json) as { i2c?: { addr?: unknown } }).i2c?.addr;
    return Array.isArray(addr) ? addr.map((a) => formatAddr(parseAddr(a))) : [];
  } catch {
    return [];
  }
}

function AddressPicker({ addresses, value, onChange }: { addresses: string[]; value: string; onChange(addr: string): void }) {
  if (addresses.length < 2) return <span className={s.mono}>{value || 'no address'}</span>;
  const options = addresses.map((a) => ({ value: a, label: a }));
  if (addresses.length > 4) return <Select value={value} options={options} onChange={onChange} size="s" keepCase aria-label="I2C address" />;
  return <Segmented value={value} options={options} onChange={onChange} size="s" keepCase aria-label="I2C address" />;
}

// ---------------------------------------------------------------------------------------------------------------------
// Reports

function CheckReport({ result }: { result: CheckResult }) {
  const passed = result.tests.filter((t) => t.pass).length;
  return (
    <li className={s.report}>
      <div className={s.rowTitle}>
        <Badge tone={result.ok ? 'ok' : 'error'} dot>
          {result.ok ? 'valid' : 'problems'}
        </Badge>
        {result.tests.length > 0 && (
          <span className={s.note}>
            {passed} of {result.tests.length} test vectors pass
          </span>
        )}
      </div>
      {result.problems.length > 0 && (
        <ul className={s.problemList}>
          {result.problems.map((p, i) => (
            <li key={i}>
              <span className={s.mono}>
                {p.path}
                {p.col !== undefined ? `:${p.col}` : ''}
              </span>{' '}
              {p.msg}
            </li>
          ))}
        </ul>
      )}
      {result.truncated && <p className={s.note}>The device listed only the first problems and test results.</p>}
      {result.tests.some((t) => !t.pass) && (
        <table className={s.table}>
          <tbody>
            {result.tests.map((t) => (
              <tr key={t.name}>
                <td>{t.name}</td>
                <td className={t.pass ? s.pass : s.fail}>{t.pass ? 'pass' : 'fail'}</td>
                <td>{t.msg ?? ''}</td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
    </li>
  );
}

function TestReport({ result }: { result: TestResult }) {
  const ports = Object.keys(result.polls[0]?.outputs ?? {});
  const vector = 'test_vector' in result ? result.test_vector : undefined;
  return (
    <li className={s.report}>
      <div className={s.rowTitle}>
        <Badge tone={result.init.ok ? 'ok' : 'error'} dot>
          {result.init.ok ? 'init ok' : 'init failed'}
        </Badge>
        {vector !== undefined && (
          <Button size="s" variant="quiet" onClick={() => void copyText(JSON.stringify(vector, null, 2), 'Test vector')}>
            <ClipboardCopy {...ICON} /> Copy as test vector
          </Button>
        )}
      </div>
      {!result.init.ok && result.init.err !== undefined && <SequenceError err={result.init.err} />}
      {ports.length > 0 && (
        <table className={s.table}>
          <thead>
            <tr>
              <th>Output</th>
              {result.polls.map((_, i) => (
                <th key={i}>Poll {i + 1}</th>
              ))}
            </tr>
          </thead>
          <tbody>
            {ports.map((port) => (
              <tr key={port}>
                <td>{port}</td>
                {result.polls.map((poll, i) => (
                  <td key={i}>{formatRaw(poll.outputs[port])}</td>
                ))}
              </tr>
            ))}
          </tbody>
        </table>
      )}
      {result.trace.length > 0 && <pre className={s.result}>{result.trace.map(traceLine).join('\n')}</pre>}
    </li>
  );
}

/** "poll 0  w 2c06  r 6a3f…" — one bus transaction per line (SPI: "c"/"d" with D/C, "x" full duplex; UART: tx, rx). */
function traceLine(t: TestResult['trace'][number]): string {
  const phase = `${t.phase ?? ''}${t.poll !== undefined ? ` ${t.poll}` : ''}`.padEnd(7);
  const write = t.dc === 0 ? 'c' : t.dc === 1 ? 'd' : 'w';
  const parts = [
    t.at ? `@${t.at}` : '',
    t.w ? `${write} ${t.w}` : '',
    t.x ? `x ${t.x}` : '',
    t.r ? `r ${t.r}` : '',
    t.tx ? `tx ${t.tx}` : '',
    t.rx !== undefined ? `rx ${t.rx || '(nothing)'}` : '',
    t.flush ? 'drop stale bytes' : '',
    t.err ? `! ${t.err}` : '',
  ];
  return `${phase} ${parts.filter(Boolean).join('  ')}`;
}

/** Test values as the driver produced them (up to three decimals), not rounded to a display format. */
function formatRaw(value: PortValue | undefined): string {
  return typeof value === 'number' ? String(Math.round(value * 1000) / 1000) : formatPortValue(value);
}

/**
 * A failed step's error: its message in words, wrapped to the panel ("drv_init returned -1 (nack)"), and the raw
 * error object on demand.
 */
function SequenceError({ err }: { err: unknown }) {
  const { text, details } = describeError(err);
  return (
    <div className={s.errorBlock}>
      <p className={s.error}>{text}</p>
      {details && (
        <details className={s.errorDetails}>
          <summary>Details</summary>
          <pre className={s.result}>{details}</pre>
        </details>
      )}
    </div>
  );
}

function describeError(err: unknown): { text: string; details: string | null } {
  if (typeof err === 'string') return { text: err, details: null };
  if (!err || typeof err !== 'object') return { text: String(err), details: null };
  const { msg, code } = err as { msg?: unknown; code?: unknown };
  const message = typeof msg === 'string' && msg ? msg : null;
  const name = typeof code === 'string' && code ? code : null;
  const text = message && name ? `${message} (${name})` : (message ?? name ?? 'Failed');
  return { text, details: JSON.stringify(err, null, 2) };
}
