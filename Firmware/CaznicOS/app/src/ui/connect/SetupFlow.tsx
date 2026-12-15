/**
 * New device: the guided first setup of a board (PLAN §7.8). Plug in → install the bundled firmware with real progress →
 * wait for the restart → first connection → name and basics → done. Each step is a card with the board on a stage
 * beside it: the camera moves to what the step is about. The desktop app carries the firmware and lists the boards
 * itself; a browser installs over Web Serial and asks for the port in its own chooser, and one without Web Serial gets
 * a clear note instead.
 */
import { useEffect, useRef, useState, type ReactNode } from 'react';
import { Bluetooth, Check, CircleCheck, Usb } from 'lucide-react';
import s from './connect.module.css';
import st from './setup.module.css';
import { patch, useStore } from '../../state/store';
import { useFlash } from '../../state/flash';
import { SETUP_STEPS, setSetupStep, showView, useConnectFlow, type SetupStep } from '../../state/connect-flow';
import { run } from '../../api';
import { toAppError } from '../../protocol/errors';
import { getProvider } from '../../device/transports';
import { Button, Field, Select, TextField } from '../components';
import { usePlatform } from '../platform-context';
import { useExpert, useHasControl } from '../hooks';
import { BLE_OPTIONS, CELL_OPTIONS, deviceNameProblem } from '../settings/DeviceGroups';
import { INFO, LABEL } from '../strings';
import type { DeviceHint, FirmwareManifest, FlashProgress, Platform } from '../../platform';
import { STAGE_LABEL, boardLabel } from './FlashFlow';
import { ConnectSteps, ErrorPanel, ViewHead, connectTo, explainConnectError, type ExplainedError } from './ConnectProgress';
import { BoardStage, type Spot } from './BoardStage';

type Step = Exclude<SetupStep, 'done'>;

const STEP_LABEL: Record<Step, string> = {
  plug: 'Plug in',
  install: 'Install',
  restart: 'Restart',
  connect: 'Connect',
  settings: 'Name',
};

const STEPS = SETUP_STEPS.filter((step): step is Step => step !== 'done');

/** How long the board may take to come back after flashing before the setup says so. */
const RESTART_WAIT_S = 20;
/** First connection: tries, and the pause between them (the board may still be starting). */
const CONNECT_TRIES = 4;
const CONNECT_PAUSE_MS = 2000;
/** Download-mode help: how long each of its three moves is shown on the board. */
const HELP_STEP_MS = 1600;
/** Desktop: the help opens by itself when no board turned up after this long. */
const HELP_AFTER_S = 8;

const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));

export function SetupFlow() {
  const step = useConnectFlow((state) => state.setupStep);
  const flashing = useFlash((state) => state.running);
  const connected = useStore((state) => state.connection.status === 'ready');
  const connecting = useStore((state) => state.connection.status === 'connecting');
  useInlineFlash();

  // A flash an AI started while the setup is open is shown here too.
  useEffect(() => {
    if (flashing && step === 'plug') setSetupStep('install');
  }, [flashing, step]);

  return (
    <>
      <ViewHead title="Set up a new device" onBack={() => showView(connected ? 'configure' : 'start')} backDisabled={flashing || connecting} />
      <Stepper current={step} />
      {step === 'plug' && <PlugStep />}
      {step === 'install' && <InstallStep />}
      {step === 'restart' && <RestartStep />}
      {step === 'connect' && <ConnectStep />}
      {step === 'settings' && <SettingsStep />}
      {step === 'done' && <DoneStep />}
    </>
  );
}

/** While the setup is open it shows the flash itself; the dialog must not open on top, nor afterwards. */
function useInlineFlash(): void {
  useEffect(() => {
    useFlash.setState({ inline: true });
    return () => useFlash.setState({ inline: false, dialog: false });
  }, []);
}

function Stepper({ current }: { current: SetupStep }) {
  const index = SETUP_STEPS.indexOf(current);
  return (
    <ol className={st.stepper} aria-label="Setup steps">
      {STEPS.map((step, i) => {
        const state = i < index ? 'done' : i === index ? 'active' : 'todo';
        return (
          <li key={step} className={st.stepperItem} data-state={state} aria-current={state === 'active' ? 'step' : undefined}>
            <span className={st.stepperMark}>{state === 'done' ? <Check size={13} aria-label="Done" /> : i + 1}</span>
            <span className={st.stepperLabel}>{STEP_LABEL[step]}</span>
          </li>
        );
      })}
    </ol>
  );
}

interface CardProps {
  step: SetupStep;
  stage: ReactNode;
  title: string;
  lead?: ReactNode;
  children?: ReactNode;
  actions?: ReactNode;
  eyebrow?: string;
}

/** One step: the board stage on the left, the words and controls on the right. */
function SetupCard({ step, stage, title, lead, children, actions, eyebrow }: CardProps) {
  const number = SETUP_STEPS.indexOf(step) + 1;
  return (
    <section className={st.card} aria-label={title}>
      <div className={st.cardStage}>{stage}</div>
      <div className={st.cardBody} key={`${step}:${title}`}>
        <span className={`label ${st.eyebrow}`}>{eyebrow ?? `Step ${number} of ${STEPS.length}`}</span>
        <h2 className={st.title}>{title}</h2>
        {lead && <p className={st.lead}>{lead}</p>}
        {children}
        {actions && <div className={st.actions}>{actions}</div>}
      </div>
    </section>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Download mode: three moves, shown one after the other on the board

const HELP_MOVES = ['Hold BOOT', 'Press and release RESET', 'Release BOOT'];

/** The board's marks for move `index` of the download-mode help. */
function helpSpots(index: number): Spot[] {
  if (index === 0) return [{ id: 'BOOT', label: 'HOLD', tone: 'accent' }, { id: 'RESET', tone: 'quiet' }];
  if (index === 1) return [{ id: 'BOOT', label: 'HOLD', tone: 'quiet' }, { id: 'RESET', label: 'PRESS', tone: 'accent' }];
  return [{ id: 'BOOT', label: 'RELEASE', tone: 'ok' }, { id: 'RESET', tone: 'quiet' }];
}

/** Whether the help is open, and the move it shows; the moves repeat while it is open. */
function useHelp(openAfter?: number | null) {
  const [open, setOpen] = useState(false);
  const [move, setMove] = useState(0);
  const opened = useRef(false);
  useEffect(() => {
    if (openAfter === undefined || openAfter === null || opened.current) return;
    if (openAfter >= HELP_AFTER_S) {
      opened.current = true;
      setOpen(true);
    }
  }, [openAfter]);
  useEffect(() => {
    if (!open) return;
    setMove(0);
    const timer = setInterval(() => setMove((m) => (m + 1) % HELP_MOVES.length), HELP_STEP_MS);
    return () => clearInterval(timer);
  }, [open]);
  return { open, move, toggle: () => setOpen((o) => !o), show: () => setOpen(true) };
}

function Help({ help, lead }: { help: ReturnType<typeof useHelp>; lead: string }) {
  return (
    <div className={st.help}>
      <button type="button" className={st.helpToggle} aria-expanded={help.open} onClick={help.toggle}>
        {help.open ? 'Hide the help' : lead}
      </button>
      {help.open && (
        <>
          <span className="muted">A blank or crashed board may need download mode first:</span>
          <ol className={st.helpSteps} aria-live="polite">
            {HELP_MOVES.map((move, i) => (
              <li key={move} data-now={i === help.move}>
                {move}
              </li>
            ))}
          </ol>
        </>
      )}
    </div>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// 1 Plug in

/** The firmware this app carries: undefined while it loads, null when there is none. */
function useManifest(platform: Platform): FirmwareManifest | null | undefined {
  const [manifest, setManifest] = useState<FirmwareManifest | null | undefined>(undefined);
  useEffect(() => {
    if (!platform.flasher) return setManifest(null);
    let alive = true;
    platform.flasher.manifest().then(
      (m) => alive && setManifest(m),
      () => alive && setManifest(null),
    );
    return () => {
      alive = false;
    };
  }, [platform]);
  return manifest;
}

/** The desktop app finds USB boards itself; a browser asks for the port in its chooser when installing. */
function useListsBoards(): boolean {
  const platform = usePlatform();
  return platform.kind === 'desktop' && Boolean(getProvider('usb')?.list);
}

/** USB boards, looked for every second while `active`; null before the first answer. */
function useBoards(active: boolean): DeviceHint[] | null {
  const [boards, setBoards] = useState<DeviceHint[] | null>(null);
  useEffect(() => {
    const provider = getProvider('usb');
    if (!active || !provider?.list) return;
    let alive = true;
    const look = () =>
      provider.list!().then(
        (found) => alive && setBoards(found),
        () => alive && setBoards([]),
      );
    void look();
    const timer = setInterval(() => void look(), 1000);
    return () => {
      alive = false;
      clearInterval(timer);
    };
  }, [active]);
  return boards;
}

/** Seconds since mount, counted every half second. */
function useElapsed(): number {
  const [start] = useState(() => Date.now());
  const [now, setNow] = useState(start);
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 500);
    return () => clearInterval(timer);
  }, []);
  return Math.floor((now - start) / 1000);
}

function PlugStep() {
  const platform = usePlatform();
  const manifest = useManifest(platform);
  const listsBoards = useListsBoards();
  const boards = useBoards(listsBoards);
  const port = useConnectFlow((state) => state.port);
  const seconds = useElapsed();
  const availability = platform.flasher?.availability() ?? { ok: false, reason: 'This app cannot install firmware' };
  const found = boards?.find((b) => b.id === port);
  const help = useHelp(listsBoards && !found ? seconds : null);

  // The first board found is chosen; a chosen board that disappears is replaced.
  useEffect(() => {
    if (boards && !boards.some((b) => b.id === port)) useConnectFlow.setState({ port: boards[0]?.id ?? '' });
  }, [boards, port]);

  if (!availability.ok) {
    return (
      <SetupCard
        step="plug"
        stage={<BoardStage view="usb" spots={[{ id: 'J1', label: 'USB-C', tone: 'quiet' }]} />}
        title="This browser cannot install firmware"
        lead={`${availability.reason}. Installing needs Web Serial: use Chrome, Edge or Opera on a computer, or the caznic connect desktop app, which has the firmware built in.`}
        actions={
          <>
            <Button variant="quiet" onClick={() => void connectTo({ transport: 'sim', label: 'the simulator' })}>
              Try without a device
            </Button>
            <Button variant="primary" onClick={() => showView('configure')}>
              Configure a device
            </Button>
          </>
        }
      >
        <p className="muted">A board that already runs CaznicOS can still be configured here over Bluetooth.</p>
      </SetupCard>
    );
  }

  const ready = Boolean(manifest) && (!listsBoards || Boolean(found));
  const stage = help.open ? (
    <BoardStage view="buttons" spots={helpSpots(help.move)} caption={HELP_MOVES[help.move]} />
  ) : (
    <BoardStage
      view="usb"
      spots={[{ id: 'J1', label: 'USB-C', tone: found ? 'ok' : 'accent' }]}
      caption={
        found ? (
          <>
            <CircleCheck size={14} aria-hidden /> {boardLabel(found)}
          </>
        ) : undefined
      }
    />
  );

  return (
    <SetupCard
      step="plug"
      stage={stage}
      title="Plug in the board"
      lead="Connect the board’s USB-C socket to this computer. Use a data cable: some cables only charge. USB powers the board for this, so the battery can stay off."
      actions={
        <Button variant="primary" className={st.big} disabled={!ready} onClick={() => setSetupStep('install')}>
          Next
        </Button>
      }
    >
      {listsBoards ? (
        <div className={st.status} data-tone={found ? 'ok' : undefined} aria-live="polite">
          {!boards?.length ? (
            <>
              <i className={st.searchDot} />
              <span>Looking for the board…</span>
              {seconds >= 3 && <span className="value muted">{seconds} s</span>}
            </>
          ) : boards.length === 1 ? (
            <>
              <CircleCheck size={16} aria-hidden />
              <span>Found {boardLabel(boards[0]!)}</span>
            </>
          ) : (
            <>
              <CircleCheck size={16} aria-hidden />
              <Select value={port} options={boards.map((b) => ({ value: b.id, label: boardLabel(b) }))} onChange={(id) => useConnectFlow.setState({ port: id })} keepCase aria-label="Board" />
            </>
          )}
        </div>
      ) : (
        <div className={st.status}>
          <Usb size={16} aria-hidden />
          <span>When you click Install, the browser asks for the port. Pick the board: it is often called “USB JTAG/serial debug unit”.</span>
        </div>
      )}

      {manifest === null && (
        <p className={s.flashError} role="alert">
          {platform.kind === 'desktop'
            ? 'This copy of the app has no firmware built in, so it cannot install one. Build the firmware and the app again (npm run firmware:build, then npm run build:desktop).'
            : 'The firmware could not be loaded. Check the internet connection and reload the page.'}
        </p>
      )}

      <Help help={help} lead="Board not found?" />
    </SetupCard>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// 2 Install

/** Each stage's share of the whole run, for one number from 0 to 100 %. Erasing only counts when it happens. */
function overall(progress: FlashProgress | null, erase: boolean): number {
  if (!progress) return 0;
  const weights: [FlashProgress['stage'], number][] = [
    ['connect', 3],
    ['detect', 4],
    ['erase', erase ? 15 : 0],
    ['write', erase ? 70 : 85],
    ['verify', 5],
    ['reset', 3],
  ];
  if (progress.stage === 'done') return 1;
  let before = 0;
  for (const [stage, weight] of weights) {
    if (stage === progress.stage) return (before + weight * Math.min(Math.max(progress.fraction, 0), 1)) / 100;
    before += weight;
  }
  return 0;
}

const SHOWN_STAGES: FlashProgress['stage'][] = ['connect', 'detect', 'erase', 'write', 'verify', 'reset'];

/** Short names for the chips under the number. */
const CHIP: Record<FlashProgress['stage'], string> = {
  connect: 'Connect',
  detect: 'Check chip',
  erase: 'Erase',
  write: 'Write',
  verify: 'Verify',
  reset: 'Restart',
  done: 'Done',
};

function InstallStep() {
  const platform = usePlatform();
  const manifest = useManifest(platform);
  const flash = useFlash();
  const erase = useConnectFlow((state) => state.erase);
  const port = useConnectFlow((state) => state.port);
  const listsBoards = useListsBoards();
  const boards = useBoards(listsBoards && !flash.running);
  const board = boards?.find((b) => b.id === port);
  const done = flash.progress?.stage === 'done';
  const started = flash.running || Boolean(flash.progress);
  const help = useHelp();

  // A fresh start each time the step opens; a run already going (started by an AI) is kept.
  useEffect(() => {
    if (!useFlash.getState().running) useFlash.setState({ progress: null, error: null });
  }, []);

  useEffect(() => {
    if (done) setSetupStep('restart');
  }, [done]);

  // A failed run shows how to put the board into download mode.
  const failed = Boolean(flash.error);
  const { show } = help;
  useEffect(() => {
    if (failed) show(); // once per failure; `show` itself is new every render
  }, [failed]);

  const start = () => {
    useFlash.setState({ progress: null, error: null });
    void run('firmware.flash', { erase, ...(listsBoards && port ? { port } : {}) }).catch((error: unknown) => {
      // Closing the browser's port chooser is no failure.
      if ((error as Error).name === 'NotFoundError') return useFlash.setState({ error: null, progress: null });
      if (!useFlash.getState().error) useFlash.setState({ error: toAppError(error).message });
    });
  };

  const fraction = overall(flash.progress, erase);
  const percent = Math.round(fraction * 100);
  const current = flash.progress?.stage ?? 'connect';
  const writing = flash.running && current !== 'connect' && current !== 'detect';

  const stage = help.open ? (
    <BoardStage view="buttons" spots={helpSpots(help.move)} caption={HELP_MOVES[help.move]} />
  ) : (
    <BoardStage
      view="mcu"
      spots={[{ id: 'U1', label: 'ESP32-S3', tone: done ? 'ok' : started && !failed ? 'accent' : 'quiet' }, { id: 'J1', tone: 'quiet' }]}
      flow={writing}
      caption={flash.running ? (flash.progress?.message ?? STAGE_LABEL[current]) : undefined}
    />
  );

  return (
    <SetupCard
      step="install"
      stage={stage}
      title={flash.running ? 'Installing' : manifest ? `Install CaznicOS ${manifest.version}` : 'Install CaznicOS'}
      lead={
        flash.running
          ? 'Keep the cable plugged in. The board restarts by itself when it is done.'
          : 'For the Caznic main board V2 with an ESP32-S3, 8 MB PSRAM and 4 to 16 MB flash. The chip is checked before anything is written.'
      }
      actions={
        !flash.running && (
          <>
            <Button variant="quiet" onClick={() => setSetupStep('plug')}>
              Back
            </Button>
            <Button variant={erase ? 'danger' : 'primary'} className={st.big} disabled={!manifest || (listsBoards && !port)} onClick={start}>
              {failed ? 'Try again' : erase ? 'Erase and install' : 'Install'}
            </Button>
          </>
        )
      }
    >
      {!started && !failed && (
        <>
          <div className={st.choices} role="radiogroup" aria-label="What to keep">
            <Choice selected={erase} onSelect={() => useConnectFlow.setState({ erase: true })} title="Clean install" text="Erases the whole board first. Right for a new, blank or broken board." />
            <Choice selected={!erase} onSelect={() => useConnectFlow.setState({ erase: false })} title="Keep stored data" text="Keeps configurations, drivers and settings already on the board." />
          </div>
          {listsBoards && (
            <div className={st.status} data-tone={board ? 'ok' : undefined}>
              {board ? <CircleCheck size={16} aria-hidden /> : <i className={st.searchDot} />}
              <span>{board ? boardLabel(board) : 'Looking for the board…'}</span>
            </div>
          )}
        </>
      )}

      {started && !failed && (
        <div aria-live="polite">
          <div className={st.readout}>
            <span className={st.percent}>
              {percent}
              <small>%</small>
            </span>
            <span className={st.stageName}>{STAGE_LABEL[done ? 'done' : current]}</span>
          </div>
          <div className={st.bar} data-done={done} role="progressbar" aria-label="Installing" aria-valuenow={percent} aria-valuemin={0} aria-valuemax={100}>
            <div className={st.barFill} style={{ width: `${percent}%` }} />
          </div>
          <div className={st.chips} style={{ marginTop: 'var(--s3)' }}>
            {SHOWN_STAGES.filter((stage) => stage !== 'erase' || erase).map((stage) => {
              const order = SHOWN_STAGES.indexOf(stage);
              const at = SHOWN_STAGES.indexOf(current);
              const state = done || order < at ? 'done' : order === at ? 'active' : 'todo';
              return (
                <span key={stage} className={st.chip} data-state={state}>
                  {state === 'done' && <Check size={11} aria-hidden />}
                  {CHIP[stage]}
                </span>
              );
            })}
          </div>
        </div>
      )}

      {failed && <ErrorPanel error={{ title: 'Installing failed', message: flash.error!, maybeBlank: false }} />}

      {!flash.running && <Help help={help} lead="The board cannot be reached?" />}
    </SetupCard>
  );
}

function Choice({ selected, onSelect, title, text }: { selected: boolean; onSelect(): void; title: string; text: string }) {
  return (
    <button type="button" role="radio" aria-checked={selected} className={st.choice} data-selected={selected} onClick={onSelect}>
      <span className={`label ${st.choiceTitle}`}>{title}</span>
      <span className="muted">{text}</span>
    </button>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// 3 Restart

function RestartStep() {
  const listsBoards = useListsBoards();
  const port = useConnectFlow((state) => state.port);
  const seconds = useElapsed();
  const boards = useBoards(listsBoards && seconds >= 2);
  const late = seconds >= RESTART_WAIT_S;

  // Desktop: on as soon as the board is listed again. Browser: it cannot see the port come back, so a short pause.
  useEffect(() => {
    if (late) return;
    if (listsBoards ? Boolean(boards?.length) && seconds >= 2 : seconds >= 3) {
      if (listsBoards && boards && !boards.some((b) => b.id === port) && boards.length === 1) useConnectFlow.setState({ port: boards[0]!.id });
      setSetupStep('connect');
    }
  }, [boards, listsBoards, port, seconds, late]);

  return (
    <SetupCard
      step="restart"
      stage={<BoardStage view="board" leds={late ? 'off' : 'blink'} caption={late ? 'No sign of the board' : 'Starting CaznicOS…'} />}
      title={late ? 'The board did not come back' : 'CaznicOS is installed'}
      lead={late ? 'Press RESET on the board, or unplug it and plug it in again, then connect.' : 'The board restarts with the new firmware. This takes a few seconds.'}
      actions={
        late && (
          <Button variant="primary" className={st.big} onClick={() => setSetupStep('connect')}>
            Connect anyway
          </Button>
        )
      }
    >
      {!late && (
        <div className={st.status} aria-live="polite">
          <i className={st.searchDot} />
          <span>Waiting for the board</span>
          <span className="value muted">{seconds} s</span>
        </div>
      )}
    </SetupCard>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// 4 First connection

type ConnectPhase = { phase: 'connecting'; tries: number } | { phase: 'choose' } | { phase: 'failed'; error: ExplainedError; code: string };

/** The board to connect to: the one just flashed, or the only one there. */
async function findBoard(port: string): Promise<DeviceHint | undefined> {
  const provider = getProvider('usb');
  if (!provider?.list) return undefined;
  const boards = await provider.list().catch(() => [] as DeviceHint[]);
  return boards.find((b) => b.id === port) ?? (boards.length === 1 ? boards[0] : undefined);
}

function ConnectStep() {
  const platform = usePlatform();
  const port = useConnectFlow((state) => state.port);
  const [state, setState] = useState<ConnectPhase>({ phase: 'connecting', tries: 1 });
  const alive = useRef(true);
  const started = useRef(false);

  const attempt = async () => {
    for (let tries = 1; tries <= CONNECT_TRIES; tries++) {
      if (!alive.current) return;
      setState({ phase: 'connecting', tries });
      const board = await findBoard(port);
      // A browser opens its chooser only from a click: without a port it already knows, the person picks it.
      if (platform.kind === 'web' && !board) return setState({ phase: 'choose' });
      const ok = await connectTo({ transport: 'usb', ...(board ? { device: board.id } : {}), label: board?.label ?? 'the board' });
      if (!alive.current) return;
      if (ok) return setSetupStep('settings');
      const error = useStore.getState().connection.error;
      if (!error) return setState({ phase: 'choose' }); // cancelled
      // Firmware too old or new, or another app holding the board: another try does not change that.
      if (tries === CONNECT_TRIES || ['fw_too_old', 'fw_too_new', 'busy'].includes(error.code)) {
        return setState({ phase: 'failed', code: error.code, error: explainConnectError(error, useConnectFlow.getState().lastStep, 'usb') });
      }
      patch('connection', { error: null });
      await sleep(CONNECT_PAUSE_MS);
    }
  };

  useEffect(() => {
    alive.current = true;
    // Once per visit, also under React's double start in development.
    if (!started.current) {
      started.current = true;
      void attempt();
    }
    return () => {
      alive.current = false;
    };
  }, []);

  const choose = async () => {
    setState({ phase: 'connecting', tries: 1 });
    const ok = await connectTo({ transport: 'usb', label: 'the board' });
    if (ok) return setSetupStep('settings');
    const error = useStore.getState().connection.error;
    setState(error ? { phase: 'failed', code: error.code, error: explainConnectError(error, useConnectFlow.getState().lastStep, 'usb') } : { phase: 'choose' });
  };

  return (
    <SetupCard
      step="connect"
      stage={<BoardStage view="board" leds={state.phase === 'failed' ? 'off' : 'blink'} />}
      title={state.phase === 'failed' ? 'No connection yet' : 'First connection'}
      lead={
        state.phase === 'choose'
          ? 'Choose the board in the browser’s window to connect to it.'
          : state.phase === 'failed'
            ? state.code === 'busy'
              ? undefined
              : 'Press RESET on the board, or unplug it and plug it in again, then try again.'
            : 'The app says hello to CaznicOS and loads what runs on the board.'
      }
      actions={
        state.phase === 'choose' ? (
          <Button variant="primary" className={st.big} onClick={() => void choose()}>
            Choose the board
          </Button>
        ) : state.phase === 'failed' ? (
          <>
            <Button variant="quiet" onClick={() => setSetupStep('install')}>
              Install again
            </Button>
            <Button variant="primary" className={st.big} onClick={() => void attempt()}>
              Try again
            </Button>
          </>
        ) : undefined
      }
    >
      {state.phase === 'connecting' && (
        <>
          <ConnectSteps target="the board" browserChooser={platform.kind === 'web'} />
          {state.tries > 1 && <p className="muted">The board may still be starting. Try {state.tries} of {CONNECT_TRIES}.</p>}
        </>
      )}
      {state.phase === 'failed' && <ErrorPanel error={state.error} />}
    </SetupCard>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// 5 Name and basics

function SettingsStep() {
  const settings = useStore((state) => state.device.settings);
  const hello = useStore((state) => state.device.hello);
  const bat = useStore((state) => state.device.sys?.bat);
  const expert = useExpert();
  const control = useHasControl();
  const [name, setName] = useState(settings?.name ?? hello?.name ?? '');
  const [nameProblem, setNameProblem] = useState<string | null>(null);
  const [cells, setCells] = useState(String(settings?.protect.cells ?? 'auto'));
  const [ble, setBle] = useState(settings?.ble.mode ?? 'always');
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const detected =
    bat?.src === 'bat' && bat.cells
      ? `${bat.cells} cells detected${typeof bat.v === 'number' ? ` (${bat.v.toFixed(1)} V)` : ''}`
      : 'Detected when a battery is connected';

  const save = async () => {
    if (!settings) return setSetupStep('done');
    const change: Parameters<typeof run<'device.set_settings'>>[1] = {};
    if (name !== settings.name) change.name = name;
    if (ble !== settings.ble.mode) change.ble = { mode: ble as 'always' | 'button' | 'off' };
    if (expert && cells !== String(settings.protect.cells)) change.protect = { cells: cells === 'auto' ? 'auto' : Number(cells) };
    if (!Object.keys(change).length) return setSetupStep('done');
    setSaving(true);
    setError(null);
    try {
      await run('device.set_settings', change);
      setSetupStep('done');
    } catch (e) {
      const appError = toAppError(e);
      if (appError.code !== 'cancelled') setError(appError.hint ? `${appError.message} ${appError.hint}` : appError.message);
    } finally {
      setSaving(false);
    }
  };

  return (
    <SetupCard
      step="settings"
      stage={
        <BoardStage
          view="board"
          leds="on"
          caption={
            ble === 'off' ? undefined : (
              <>
                <Bluetooth size={14} aria-hidden /> {name || '…'}
              </>
            )
          }
        />
      }
      title="Give it a name"
      lead="It shows in the app and is the Bluetooth name. All of this is stored on the board at once and can be changed later in Settings."
      actions={
        <>
          <Button variant="quiet" disabled={saving} onClick={() => setSetupStep('done')}>
            Skip
          </Button>
          <Button variant="primary" className={st.big} disabled={saving || Boolean(nameProblem) || !control} onClick={() => void save()}>
            {saving ? 'Saving…' : 'Save'}
          </Button>
        </>
      }
    >
      <div className={st.form}>
        <Field label="Device name" error={nameProblem} note="Up to 24 characters">
          <TextField value={name} onChange={setName} validate={deviceNameProblem} onProblem={setNameProblem} maxLength={24} disabled={!control} aria-label="Device name" />
        </Field>
        <Field label="Battery cells" info={INFO.protectCells} note={expert ? detected : `${detected}. Change it in Expert mode if it is wrong.`}>
          {expert ? (
            <Select value={cells} options={CELL_OPTIONS} onChange={setCells} disabled={!control} aria-label="Battery cells" />
          ) : (
            <span className={st.readonly}>{cells === 'auto' ? 'Auto' : `${cells}S`}</span>
          )}
        </Field>
        <Field label="Bluetooth" info={INFO.bleMode}>
          <Select value={ble} options={BLE_OPTIONS} onChange={setBle} disabled={!control} aria-label="Bluetooth" />
        </Field>
      </div>
      {!control && <p className="muted">Another app controls the board, so these cannot be changed now.</p>}
      {error && (
        <p className={s.flashError} role="alert">
          {error}
        </p>
      )}
    </SetupCard>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Done

function DoneStep() {
  const hello = useStore((state) => state.device.hello);
  const settings = useStore((state) => state.device.settings);
  const kind = useStore((state) => state.connection.kind);
  const name = settings?.name ?? hello?.name ?? 'The board';
  const bluetooth = BLE_OPTIONS.find((o) => o.value === settings?.ble.mode)?.label;
  const start = () => {
    patch('ui', { tab: 'dashboard' });
    showView('configure');
  };
  return (
    <SetupCard
      step="done"
      eyebrow="All set"
      stage={<BoardStage view="board" leds="on" celebrate />}
      title={`${name} is ready`}
      lead="CaznicOS runs on the board and the app is connected. Next: try the buttons and the motor on the dashboard."
      actions={
        <Button variant="primary" className={st.big} onClick={start} autoFocus>
          Start
        </Button>
      }
    >
      <dl className={st.summary}>
        <dt>Firmware</dt>
        <dd>CaznicOS {hello?.fw}</dd>
        <dt>Connected over</dt>
        <dd>{kind ? LABEL.transports[kind] : '–'}</dd>
        {bluetooth && (
          <>
            <dt>Bluetooth</dt>
            <dd>{bluetooth}</dd>
          </>
        )}
      </dl>
    </SetupCard>
  );
}
