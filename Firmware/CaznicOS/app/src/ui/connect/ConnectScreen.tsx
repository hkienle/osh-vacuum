/**
 * The Connect screen (PLAN §9.5): USB, Bluetooth, Flash — three equal tiles — and "Try without a device".
 * Both links lead to the same app afterwards. On desktop a tile expands into a device list; the last device is
 * reconnected automatically when it is around.
 */
import { useEffect, useState } from 'react';
import s from './connect.module.css';
import { useStore } from '../../state/store';
import { act, run } from '../../api';
import { toAppError } from '../../protocol/errors';
import { openFlashDialog } from '../../state/flash';
import { getProvider } from '../../device/transports';
import { LAST_DEVICE_KEY } from '../../api/commands/connection';
import { Button, InfoDot } from '../components';
import { INFO, LABEL } from '../strings';
import { usePlatform } from '../platform-context';
import type { DeviceHint, TransportKind } from '../../platform';
import { McpPanel } from './McpPanel';

const STEPS = ['Choosing', 'Opening', 'Handshake', 'Catalog', 'Configurations', 'Running graph', 'Live data'];

export function ConnectScreen() {
  const platform = usePlatform();
  const connection = useStore((st) => st.connection);
  const [expanded, setExpanded] = useState<TransportKind | null>(null);
  /** Devices found on desktop; null while a search runs (a Bluetooth scan takes a few seconds). */
  const [devices, setDevices] = useState<DeviceHint[] | null>(null);
  /** Why the last search failed (Bluetooth off, permission denied), shown in place of the list. */
  const [listError, setListError] = useState<string | null>(null);
  const busy = connection.status === 'connecting';

  useAutoReconnect();

  const choose = async (kind: TransportKind) => {
    const provider = getProvider(kind);
    if (!provider) return;
    if (provider.list && kind !== 'sim') {
      setExpanded(kind);
      setDevices(null);
      setListError(null);
      try {
        setDevices((await run('connection.list', { transport: kind })).devices);
      } catch (error) {
        setListError(toAppError(error).message);
        setDevices([]);
      }
      return;
    }
    await act('connection.connect', { transport: kind });
  };

  return (
    <div className={s.screen}>
      <div className={s.column}>
        <span className={s.brand}>
          CAZNIC<b>·</b>OS
        </span>

        <div className={s.tiles}>
          <TransportTile kind="usb" info={INFO.connectUsb} busy={busy && connection.kind === 'usb'} step={connection.step} onClick={() => void choose('usb')} />
          <TransportTile kind="ble" info={INFO.connectBle} busy={busy && connection.kind === 'ble'} step={connection.step} onClick={() => void choose('ble')} />
          <Tile
            name="Flash"
            verb="Install firmware"
            info={INFO.connectFlash}
            disabledReason={platform.flasher?.availability().ok === false ? platform.flasher.availability().reason : platform.flasher ? undefined : 'Not available in this app'}
            onClick={openFlashDialog}
          />
        </div>

        {busy && (
          <div className={s.row}>
            <Button size="s" onClick={() => void act('connection.cancel', {})}>
              Cancel
            </Button>
          </div>
        )}

        {expanded && (
          <DeviceList
            kind={expanded}
            devices={devices}
            error={listError}
            onPick={(hint) => void act('connection.connect', { transport: expanded, device: hint.id })}
            onRefresh={() => void choose(expanded)}
          />
        )}

        {connection.error && <ConnectError onFlash={openFlashDialog} />}

        <div className={s.row}>
          <button className={s.sim} disabled={busy} onClick={() => void act('connection.connect', { transport: 'sim' })}>
            Try without a device
          </button>
          <InfoDot text={INFO.simulator} />
        </div>

        {platform.mcp && <McpPanel />}
      </div>
    </div>
  );
}

function TransportTile({ kind, info, busy, step, onClick }: { kind: TransportKind; info: string; busy: boolean; step: string | null; onClick(): void }) {
  const provider = getProvider(kind);
  const availability = provider?.availability() ?? { ok: false, reason: 'Not available in this app' };
  return (
    <Tile
      name={LABEL.transports[kind]}
      verb="Connect"
      info={info}
      busy={busy}
      step={busy ? step : null}
      disabledReason={availability.ok ? undefined : (availability.reason ?? 'Not available')}
      onClick={onClick}
    />
  );
}

interface TileProps {
  name: string;
  verb: string;
  info: string;
  busy?: boolean;
  step?: string | null;
  disabledReason?: string | undefined;
  onClick(): void;
}

function Tile({ name, verb, info, busy, step, disabledReason, onClick }: TileProps) {
  return (
    <div className={s.tileWrap}>
      <button className={s.tile} disabled={Boolean(disabledReason)} data-busy={busy} onClick={busy ? undefined : onClick}>
        <span className={s.tileName}>{name}</span>
        {step ? <Steps current={step} /> : <span className={s.tileVerb}>{disabledReason ?? verb}</span>}
      </button>
      <span className={s.tileInfo}>
        <InfoDot text={disabledReason ? `${disabledReason}. ${info}` : info} />
      </span>
    </div>
  );
}

function Steps({ current }: { current: string }) {
  const index = STEPS.indexOf(current);
  return (
    <span className={s.steps} aria-live="polite">
      {STEPS.slice(1).map((step, i) => (
        <span key={step} className={s.step} data-state={i + 1 < index ? 'done' : i + 1 === index ? 'active' : 'todo'}>
          {step}
        </span>
      ))}
    </span>
  );
}

interface DeviceListProps {
  kind: TransportKind;
  devices: DeviceHint[] | null;
  error: string | null;
  onPick(h: DeviceHint): void;
  onRefresh(): void;
}

function DeviceList({ kind, devices, error, onPick, onRefresh }: DeviceListProps) {
  if (!devices) {
    return (
      <div className={s.devices} aria-live="polite">
        <div className={s.device}>
          <span className={`${s.deviceName} muted`}>Searching for {LABEL.transports[kind]} devices…</span>
        </div>
      </div>
    );
  }
  return (
    <div className={s.devices}>
      {devices.length === 0 && (
        <div className={s.device} role={error ? 'alert' : undefined}>
          <span className={`${s.deviceName} muted`}>{error ?? `No ${LABEL.transports[kind]} device found`}</span>
          <Button size="s" onClick={onRefresh}>Search again</Button>
        </div>
      )}
      {devices.map((d) => (
        <button key={d.id} className={s.device} onClick={() => onPick(d)}>
          <span className={s.deviceName}>{d.label}</span>
          {d.detail && <span className="muted">{d.detail}</span>}
          {d.rssi !== undefined && <span className="value muted">{d.rssi} dBm</span>}
        </button>
      ))}
    </div>
  );
}

function ConnectError({ onFlash }: { onFlash(): void }) {
  const error = useStore((st) => st.connection.error)!;
  // Only old firmware gets the button: a device newer than the app needs an app update, not a downgrade.
  const firmware = error.code === 'fw_too_old';
  return (
    <div className={s.error} role="alert">
      <span className={s.errorText}>
        {error.message}
        {error.hint && <span className={s.errorHint}>{error.hint}</span>}
      </span>
      {firmware && (
        <Button variant="primary" mono onClick={onFlash}>
          Update firmware
        </Button>
      )}
    </div>
  );
}

/** Reconnects to the last device once on start when the shell can see it without asking. */
function useAutoReconnect(): void {
  const platform = usePlatform();
  useEffect(() => {
    let cancelled = false;
    void (async () => {
      const last = await platform.prefs.get<{ transport: TransportKind; device: string | null }>(LAST_DEVICE_KEY);
      const provider = last && last.transport !== 'sim' ? getProvider(last.transport) : undefined;
      if (!last || !provider?.list || !last.device || !provider.availability().ok) return;
      const devices = await provider.list().catch(() => []);
      if (cancelled || !devices.some((d) => d.id === last.device)) return;
      await act('connection.connect', { transport: last.transport, device: last.device });
    })();
    return () => {
      cancelled = true;
    };
  }, [platform]);
}
