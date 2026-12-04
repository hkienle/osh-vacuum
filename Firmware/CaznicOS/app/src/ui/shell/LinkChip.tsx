/** Connection state in the header; a click opens the Device panel. Plus the AI chip (desktop, MCP client attached). */
import { useEffect, useState } from 'react';
import { Bluetooth, Cpu, Usb } from 'lucide-react';
import s from './shell.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { Tooltip } from '../components';
import type { TransportKind } from '../../platform';

const ICONS: Record<TransportKind, typeof Usb> = { usb: Usb, ble: Bluetooth, sim: Cpu };

export function LinkChip() {
  const status = useStore((st) => st.connection.status);
  const kind = useStore((st) => st.connection.kind);
  // The stored settings carry the name a rename just set; the hello keeps the name the device had when it connected.
  const name = useStore((st) => st.device.settings?.name ?? st.device.hello?.name ?? st.connection.label);
  const panelOpen = useStore((st) => st.ui.devicePanel !== null);
  const Icon = kind ? ICONS[kind] : Usb;

  const control = useStore((st) => st.device.hello?.control ?? true);
  if (status === 'ready' && !control) {
    return (
      <Tooltip content="Another app controls the device. You see everything but cannot change it.">
        <button className={s.link} data-state="viewonly" onClick={() => void act('connection.take_control', {})}>
          <Icon size={14} strokeWidth={1.5} />
          <span className="label" style={{ color: 'inherit' }}>View only · Take control</span>
          <span className={s.linkDot} />
        </button>
      </Tooltip>
    );
  }

  if (status === 'lost') {
    return (
      <button className={s.link} data-state="lost" onClick={() => kind && void act('connection.connect', { transport: kind })}>
        <span className={s.linkDot} />
        <span className="label" style={{ color: 'inherit' }}>Disconnected · Reconnect</span>
      </button>
    );
  }

  return (
    <Tooltip content={status === 'reconnecting' ? 'The link dropped. Reconnecting for up to 10 s.' : `${name} · Device panel`}>
      <button
        className={s.link}
        data-state={status}
        aria-expanded={panelOpen}
        onClick={() => void act('ui.navigate', { panel: panelOpen ? null : 'configurations' })}
      >
        <Icon size={14} strokeWidth={1.5} />
        <span className={s.linkName}>{status === 'reconnecting' ? 'Reconnecting…' : name}</span>
        <span className={s.linkDot} />
      </button>
    </Tooltip>
  );
}

/** Shows that an AI client is attached; lights up while it is making calls. */
export function AiChip() {
  const mcp = useStore((st) => st.mcp);
  const [busy, setBusy] = useState(false);
  useEffect(() => {
    if (!mcp.lastCallAt) return;
    setBusy(true);
    const timer = setTimeout(() => setBusy(false), 1500);
    return () => clearTimeout(timer);
  }, [mcp.lastCallAt]);
  if (!mcp.running || mcp.clients === 0) return null;
  return (
    <Tooltip content={`${mcp.clients} AI client${mcp.clients === 1 ? '' : 's'} connected over MCP`}>
      <span className={s.aiChip} data-busy={busy}>
        AI
      </span>
    </Tooltip>
  );
}
