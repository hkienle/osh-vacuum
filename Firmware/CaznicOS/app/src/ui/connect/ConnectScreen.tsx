/**
 * The Connect screen (PLAN §9.5). It starts with one choice: New device (install CaznicOS on a board, guided) or
 * Configure (connect to a board that already runs it, over USB or Bluetooth). "Try without a device" opens the
 * simulator from both. Every moment says what happens: searching, the device just clicked, each handshake step, and a
 * failure in plain words with the way to try again. The last device is reconnected automatically when it is around.
 */
import { useEffect, useState, type ReactNode } from 'react';
import { Bluetooth, Cpu, SlidersHorizontal, Usb } from 'lucide-react';
import s from './connect.module.css';
import { patch, useStore } from '../../state/store';
import { act, run } from '../../api';
import { toAppError } from '../../protocol/errors';
import { openFlashDialog } from '../../state/flash';
import { showView, useConnectFlow } from '../../state/connect-flow';
import { getProvider } from '../../device/transports';
import { LAST_DEVICE_KEY } from '../../api/commands/connection';
import { Button, InfoDot } from '../components';
import { INFO, LABEL } from '../strings';
import { usePlatform } from '../platform-context';
import type { DeviceHint, TransportKind } from '../../platform';
import { McpPanel } from './McpPanel';
import { ConnectSteps, ErrorPanel, Spinner, ViewHead, connectTo, explainConnectError } from './ConnectProgress';
import { SetupFlow } from './SetupFlow';

/** Where the desktop app and the firmware are published (.github/workflows/caznicos-release.yml). */
export const RELEASES_URL = 'https://github.com/hkienle/osh-vacuum/releases';

export function ConnectScreen() {
  const platform = usePlatform();
  const view = useView();
  useAutoReconnect();

  return (
    <div className={s.screen}>
      <div className={s.column}>
        <span className={s.brand}>
          <span className={s.brandName}>CAZNIC</span>
          <b>·</b>
          <span className={s.brandSuffix}>OS</span>
        </span>
        <div key={view} className={s.view}>
          {view === 'start' && <Start />}
          {view === 'configure' && <Configure />}
          {view === 'setup' && <SetupFlow />}
          {view !== 'setup' && platform.mcp && <McpPanel />}
        </div>
        {platform.kind === 'web' && (
          <p className={`${s.releases} muted`}>
            Desktop app for macOS, Windows and Ubuntu, firmware files and release notes:{' '}
            <a href={RELEASES_URL} target="_blank" rel="noreferrer">
              GitHub Releases
            </a>
          </p>
        )}
      </div>
    </div>
  );
}

/** The chosen view; a connection already under way (automatic reconnect) or its failure shows Configure. */
function useView() {
  const view = useConnectFlow((st) => st.view);
  const busy = useStore((st) => st.connection.status === 'connecting' || st.connection.error !== null);
  return view === 'start' && busy ? 'configure' : view;
}

// ---------------------------------------------------------------------------------------------------------------------
// Start: the first choice

function Start() {
  return (
    <>
      <h1 className={s.lead}>What do you want to do?</h1>
      <div className={s.paths}>
        <PathCard
          icon={<Cpu size={20} />}
          name="New device"
          text="Set up a board for the first time: install CaznicOS over USB, connect, then name it."
          onClick={() => showView('setup')}
        />
        <PathCard
          icon={<SlidersHorizontal size={20} />}
          name="Configure"
          text="Connect to a board that already runs CaznicOS, over USB or Bluetooth."
          onClick={() => showView('configure')}
        />
      </div>
      <SimulatorLink />
    </>
  );
}

function PathCard({ icon, name, text, onClick }: { icon: ReactNode; name: string; text: string; onClick(): void }) {
  return (
    <button type="button" className={s.tile} onClick={onClick}>
      <span className={s.tileIcon}>{icon}</span>
      <span className={s.tileName}>{name}</span>
      <span className={s.tileVerb}>{text}</span>
    </button>
  );
}

function SimulatorLink() {
  const busy = useStore((st) => st.connection.status === 'connecting');
  return (
    <div className={s.row}>
      <button className={s.sim} disabled={busy} onClick={() => void connectTo({ transport: 'sim', label: 'the simulator' })}>
        Try without a device
      </button>
      <InfoDot text={INFO.simulator} />
    </div>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Configure: a board that runs CaznicOS

interface Scan {
  kind: TransportKind;
  /** null while the search runs. */
  devices: DeviceHint[] | null;
  error: string | null;
}

function Configure() {
  const platform = usePlatform();
  const connection = useStore((st) => st.connection);
  const attempt = useConnectFlow((st) => st.attempt);
  const lastStep = useConnectFlow((st) => st.lastStep);
  const [scan, setScan] = useState<Scan | null>(null);
  const busy = connection.status === 'connecting';
  // The desktop app lists devices itself; a browser shows its own chooser when connecting.
  const listable = (kind: TransportKind) => platform.kind === 'desktop' && Boolean(getProvider(kind)?.list);

  const search = async (kind: TransportKind) => {
    setScan({ kind, devices: null, error: null });
    patch('connection', { error: null });
    try {
      const devices = (await run('connection.list', { transport: kind })).devices;
      setScan((current) => (current?.kind === kind ? { kind, devices, error: null } : current));
    } catch (error) {
      const message = toAppError(error).message;
      setScan((current) => (current?.kind === kind ? { kind, devices: [], error: message } : current));
    }
  };

  const choose = (kind: TransportKind) => {
    if (listable(kind)) void search(kind);
    else void connectTo({ transport: kind, label: null });
  };

  const retry = () => {
    if (attempt) void connectTo(attempt);
  };

  const error = !busy && connection.error ? explainConnectError(connection.error, lastStep, connection.kind ?? attempt?.transport ?? null) : null;
  const target = attempt?.label ?? (connection.kind ? `the ${LABEL.transports[connection.kind]} device` : 'the device');

  return (
    <>
      <ViewHead title="Connect a device" onBack={() => showView('start')} backDisabled={busy} />
      <p className={`${s.intro} muted`}>For a board that already runs CaznicOS. Choose how it is connected to this {platform.kind === 'desktop' ? 'computer' : 'browser'}.</p>

      <div className={s.transportTiles}>
        {(['usb', 'ble'] as const).map((kind) => (
          <TransportTile
            key={kind}
            kind={kind}
            state={busy && connection.kind === kind ? 'connecting' : scan?.kind === kind && scan.devices === null ? 'searching' : 'idle'}
            disabled={busy}
            onClick={() => choose(kind)}
          />
        ))}
      </div>

      {scan && (
        <DeviceList
          scan={scan}
          connecting={busy ? (attempt?.device ?? null) : null}
          onPick={(hint) => void connectTo({ transport: scan.kind, device: hint.id, label: hint.label })}
          onRefresh={() => void search(scan.kind)}
        />
      )}

      {busy && (
        <ConnectSteps
          target={target}
          browserChooser={platform.kind === 'web' && connection.kind !== 'sim'}
          actions={<Button size="s" onClick={() => void act('connection.cancel', {})}>Cancel</Button>}
        />
      )}

      {error && (
        <ErrorPanel error={error}>
          {attempt && (
            <Button variant="primary" onClick={retry}>
              Try again
            </Button>
          )}
          {connection.error?.code === 'fw_too_old' && <Button onClick={openFlashDialog}>Update firmware</Button>}
          {error.maybeBlank && <Button onClick={() => showView('setup')}>Set up as new device</Button>}
          <Button variant="quiet" onClick={() => patch('connection', { error: null })}>
            Dismiss
          </Button>
        </ErrorPanel>
      )}

      <SimulatorLink />
    </>
  );
}

const TRANSPORT_ICON = { usb: Usb, ble: Bluetooth } as const;
const TRANSPORT_INFO = { usb: INFO.connectUsb, ble: INFO.connectBle } as const;

function TransportTile({ kind, state, disabled, onClick }: { kind: 'usb' | 'ble'; state: 'idle' | 'searching' | 'connecting'; disabled: boolean; onClick(): void }) {
  const provider = getProvider(kind);
  const availability = provider?.availability() ?? { ok: false, reason: 'Not available in this app' };
  const unavailable = availability.ok ? undefined : (availability.reason ?? 'Not available');
  const Icon = TRANSPORT_ICON[kind];
  const status =
    unavailable ??
    (state === 'searching' ? (
      <>
        <Spinner /> Searching…
      </>
    ) : state === 'connecting' ? (
      <>
        <Spinner /> Connecting…
      </>
    ) : (
      'Connect'
    ));
  return (
    <div className={s.tileWrap}>
      <button className={s.tile} disabled={Boolean(unavailable) || (disabled && state !== 'connecting')} data-busy={state !== 'idle'} onClick={state === 'idle' ? onClick : undefined}>
        <span className={s.tileIcon}>
          <Icon size={20} aria-hidden />
        </span>
        <span className={s.tileName}>{LABEL.transports[kind]}</span>
        <span className={s.tileVerb} aria-live="polite">
          {status}
        </span>
      </button>
      <span className={s.tileInfo}>
        <InfoDot text={unavailable ? `${unavailable}. ${TRANSPORT_INFO[kind]}` : TRANSPORT_INFO[kind]} />
      </span>
    </div>
  );
}

const SEARCH_NOTE: Record<TransportKind, string> = {
  usb: 'Plug the board in with a USB-C data cable.',
  ble: 'This takes a few seconds. The device must be on and visible: hold PLUS and MINUS together for 2 seconds if it shows up only after a button press.',
  sim: '',
};

function DeviceList({ scan, connecting, onPick, onRefresh }: { scan: Scan; connecting: string | null; onPick(h: DeviceHint): void; onRefresh(): void }) {
  const name = LABEL.transports[scan.kind];
  const searching = scan.devices === null;
  return (
    <section className={s.panel} aria-label={`${name} devices`}>
      <header className={s.panelHead}>
        {searching && <Spinner />}
        <span className={s.panelTitle} aria-live="polite">
          {searching
            ? `Searching for ${name} devices…`
            : scan.error
              ? `The ${name} search failed`
              : scan.devices!.length === 0
                ? `No ${name} device found`
                : `${scan.devices!.length} ${name} ${scan.devices!.length === 1 ? 'device' : 'devices'} found`}
        </span>
        <Button size="s" disabled={searching || connecting !== null} onClick={onRefresh}>
          Search again
        </Button>
      </header>
      {scan.error && (
        <p className={s.panelText} role="alert">
          {scan.error}
        </p>
      )}
      {(searching || scan.devices!.length === 0) && !scan.error && <p className={`${s.panelText} muted`}>{SEARCH_NOTE[scan.kind]}</p>}
      {scan.devices && scan.devices.length > 0 && (
        <div className={s.devices}>
          {scan.devices.map((d) => {
            const active = connecting === d.id;
            return (
              <button key={d.id} className={s.device} data-active={active} disabled={connecting !== null && !active} onClick={active ? undefined : () => onPick(d)}>
                <span className={s.deviceName}>{d.label}</span>
                {d.detail && <span className="muted">{d.detail}</span>}
                {d.rssi !== undefined && <span className="value muted">{d.rssi} dBm</span>}
                <span className={s.deviceAction}>
                  {active ? (
                    <>
                      <Spinner /> Connecting…
                    </>
                  ) : (
                    'Connect'
                  )}
                </span>
              </button>
            );
          })}
        </div>
      )}
    </section>
  );
}

/** Set once the automatic reconnect has looked: after the person disconnects, the screen must not connect again. */
let autoReconnected = false;

/** Reconnects to the last device once per app start when the shell can see it without asking. */
function useAutoReconnect(): void {
  const platform = usePlatform();
  useEffect(() => {
    let cancelled = false;
    void (async () => {
      if (autoReconnected) return;
      const last = await platform.prefs.get<{ transport: TransportKind; device: string | null }>(LAST_DEVICE_KEY);
      // The first look of this app start, found or not, is the only one (React runs a cancelled first try in development).
      if (cancelled) return;
      autoReconnected = true;
      const provider = last && last.transport !== 'sim' ? getProvider(last.transport) : undefined;
      if (!last || !provider?.list || !last.device || !provider.availability().ok) return;
      const devices = await provider.list().catch(() => []);
      const found = devices.find((d) => d.id === last.device);
      // Not during the setup, which connects by itself, nor over a connection the person started meanwhile.
      if (cancelled || !found || useStore.getState().connection.status !== 'idle' || useConnectFlow.getState().view === 'setup') return;
      await connectTo({ transport: last.transport, device: found.id, label: found.label });
    })();
    return () => {
      cancelled = true;
    };
  }, [platform]);
}
