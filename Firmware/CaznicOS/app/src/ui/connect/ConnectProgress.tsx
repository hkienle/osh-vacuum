/**
 * Connecting, shared by Configure and the first connection of the guided setup (PLAN §7.3): the attempt itself (kept
 * for "Try again"), one line per handshake step with the running one's seconds, and a failure in plain words.
 */
import { useEffect, useState, type ReactNode } from 'react';
import { ArrowLeft, Check, CircleAlert, LoaderCircle } from 'lucide-react';
import s from './connect.module.css';
import { patch, useStore, type ErrorInfo } from '../../state/store';
import { useConnectFlow, type ConnectAttempt } from '../../state/connect-flow';
import { run } from '../../api';
import { AppError, toAppError } from '../../protocol/errors';
import { Button } from '../components';
import { LABEL } from '../strings';
import type { TransportKind } from '../../platform';

/** The handshake steps `DeviceSession.connect` reports, in order, with what they mean to a person. */
const STEPS: { id: string; label(kind: TransportKind | null): string }[] = [
  { id: 'Opening', label: (kind) => (kind === 'ble' ? 'Opening the Bluetooth link' : kind === 'sim' ? 'Starting the simulator' : 'Opening the USB port') },
  { id: 'Handshake', label: () => 'Saying hello to CaznicOS' },
  { id: 'Catalog', label: () => 'Loading the module list' },
  { id: 'Configurations', label: () => 'Loading the configurations' },
  { id: 'Running graph', label: () => 'Loading the running configuration and settings' },
  { id: 'Live data', label: () => 'Starting live data' },
];

/** "while …" for an error, by the step it happened in. */
const DURING: Record<string, string> = {
  Choosing: 'while choosing the device',
  Opening: 'while opening the link',
  Handshake: 'while saying hello',
  Catalog: 'while loading the module list',
  Configurations: 'while loading the configurations',
  'Running graph': 'while loading the running configuration',
  'Live data': 'while starting live data',
};

/** Seconds after which a step gets the "takes longer" note. Bluetooth links are slow to open. */
const SLOW_S = 8;

/** Seconds since `since` changed, counted while `active`. */
function useSeconds(since: unknown, active: boolean): number {
  const [start, setStart] = useState(() => Date.now());
  const [now, setNow] = useState(() => Date.now());
  useEffect(() => {
    const at = Date.now();
    setStart(at);
    setNow(at);
  }, [since]);
  useEffect(() => {
    if (!active) return;
    const timer = setInterval(() => setNow(Date.now()), 500);
    return () => clearInterval(timer);
  }, [active]);
  return Math.floor((now - start) / 1000);
}

export function Spinner({ label }: { label?: string }) {
  return <LoaderCircle className={s.spinner} size={14} aria-hidden={label ? undefined : true} aria-label={label} />;
}

/** The step list while connecting. `browserChooser`: the web shell's system chooser is open during "Choosing". */
export function ConnectSteps({ target, browserChooser, actions }: { target: string; browserChooser: boolean; actions?: ReactNode }) {
  const connection = useStore((st) => st.connection);
  const current = connection.step ?? 'Choosing';
  const index = STEPS.findIndex((step) => step.id === current);
  const seconds = useSeconds(current, true);
  const total = useSeconds(null, true);

  return (
    <section className={s.panel} aria-live="polite" aria-label="Connecting">
      <header className={s.panelHead}>
        <Spinner />
        <span className={s.panelTitle}>Connecting to {target}</span>
        <span className="value muted">{total} s</span>
      </header>
      {current === 'Choosing' ? (
        <p className={s.panelText}>
          {browserChooser
            ? 'Choose the device in the browser’s window. It lists only CaznicOS boards.'
            : `Finding ${LABEL.transports[connection.kind ?? 'usb']} device…`}
        </p>
      ) : (
        <ol className={s.stepList}>
          {STEPS.map((step, i) => {
            const state = i < index ? 'done' : i === index ? 'active' : 'todo';
            return (
              <li key={step.id} className={s.stepItem} data-state={state}>
                <span className={s.stepIcon}>{state === 'done' ? <Check size={14} /> : state === 'active' ? <Spinner /> : null}</span>
                <span className={s.stepLabel}>{step.label(connection.kind)}</span>
                {state === 'active' && seconds >= 2 && <span className="value muted">{seconds} s</span>}
              </li>
            );
          })}
        </ol>
      )}
      {current !== 'Choosing' && seconds >= SLOW_S && (
        <p className={`${s.panelText} muted`}>
          {current === 'Opening' && connection.kind === 'ble'
            ? 'Bluetooth links can take a while. Keep the device close.'
            : 'This takes longer than usual. The app gives up by itself if the device does not answer.'}
        </p>
      )}
      {actions && <div className={s.panelActions}>{actions}</div>}
    </section>
  );
}

export interface ExplainedError {
  title: string;
  message: string;
  hint?: string;
  /** The device never answered like CaznicOS: it may need firmware first. */
  maybeBlank: boolean;
}

/** A connection error in plain words, with the step it happened in. */
export function explainConnectError(error: ErrorInfo, step: string | null, kind: TransportKind | null): ExplainedError {
  const during = step ? DURING[step] : undefined;
  const early = step === 'Opening' || step === 'Handshake';
  const noAnswer = ['timeout', 'protocol', 'internal', 'app_error', 'disconnected'].includes(error.code);
  return {
    title: `Could not connect${during ? ` ${during}` : ''}`,
    // The client's timeout names the request ("No answer to "hello""), which says nothing to a person.
    message: error.code === 'timeout' ? 'The device did not answer in time.' : error.message,
    ...(error.code === 'timeout' ? { hint: 'Check the cable, or that the device is on and close by.' } : error.hint ? { hint: error.hint } : {}),
    maybeBlank: early && noAnswer && kind === 'usb',
  };
}

/** A failed attempt: what went wrong, what to do, and the way to try again. */
export function ErrorPanel({ error, children }: { error: ExplainedError; children?: ReactNode }) {
  return (
    <section className={s.panel} data-tone="error" role="alert">
      <header className={s.panelHead}>
        <CircleAlert size={14} className={s.errorIcon} aria-hidden />
        <span className={s.panelTitle}>{error.title}</span>
      </header>
      <p className={s.panelText}>
        {error.message}
        {error.hint && <span className={s.errorHint}>{error.hint}</span>}
      </p>
      {error.maybeBlank && (
        <p className={`${s.panelText} muted`}>
          The board did not answer like CaznicOS. A new or blank board needs the firmware first: set it up as a new device.
        </p>
      )}
      {children && <div className={s.panelActions}>{children}</div>}
    </section>
  );
}

/**
 * Connects and keeps the attempt for "Try again". Errors are shown on the screen, not as a toast. A failure before the
 * handshake started (the device left the list) is not in the store yet and is put there.
 */
export async function connectTo(attempt: ConnectAttempt): Promise<boolean> {
  useConnectFlow.setState({ attempt, lastStep: null });
  try {
    const result = await run('connection.connect', { transport: attempt.transport, ...(attempt.device ? { device: attempt.device } : {}) });
    return result.connected;
  } catch (error) {
    const appError = toAppError(error);
    if (appError.code !== 'cancelled' && !useStore.getState().connection.error) patch('connection', { error: plainError(appError) });
    return false;
  }
}

/** The app's error as the screen shows it; a stale list entry gets words for people instead of for an AI. */
function plainError(error: AppError): ErrorInfo {
  if (error.code === 'not_found') return { code: 'not_found', message: 'The device is no longer there.', hint: 'Search again and pick it from the list.' };
  return { code: error.code, message: error.message, ...(error.hint ? { hint: error.hint } : {}) };
}

/** Back to the first choice, at the top of Configure and the setup. */
export function ViewHead({ title, onBack, backDisabled }: { title: string; onBack(): void; backDisabled?: boolean }) {
  return (
    <div className={s.viewHead}>
      <Button size="s" variant="quiet" onClick={onBack} disabled={backDisabled} aria-label="Back">
        <ArrowLeft size={14} aria-hidden /> Back
      </Button>
      <h1 className={s.viewTitle}>{title}</h1>
    </div>
  );
}
