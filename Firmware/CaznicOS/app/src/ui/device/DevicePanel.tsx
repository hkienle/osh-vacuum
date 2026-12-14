/**
 * The device panel (PLAN §9.5): a drawer from the link chip. Configurations, Drivers and Firmware always; Bus and Log
 * in Expert mode (§9.8); Simulator when connected to the simulator. The open tab is `ui.devicePanel`, so an AI can
 * show the user what it is doing.
 */
import type { ComponentType } from 'react';
import { X } from 'lucide-react';
import s from './device.module.css';
import { act } from '../../api';
import { useStore, type DevicePanelTab } from '../../state/store';
import { askUser } from '../../state/confirm';
import { showView } from '../../state/connect-flow';
import type { TransportKind } from '../../platform';
import { useExpert, useUnsaved } from '../hooks';
import { Button, Drawer, IconButton } from '../components';
import { ConfigurationsTab } from './ConfigurationsTab';
import { DriversTab } from './DriversTab';
import { FirmwareTab } from './FirmwareTab';
import { BusTab } from './BusTab';
import { LogTab } from './LogTab';
import { SimulatorTab } from './SimulatorTab';

const TABS: { id: DevicePanelTab; label: string; expert?: boolean; simulator?: boolean }[] = [
  { id: 'configurations', label: 'Configurations' },
  { id: 'drivers', label: 'Drivers' },
  { id: 'firmware', label: 'Firmware' },
  { id: 'bus', label: 'Bus', expert: true },
  { id: 'log', label: 'Log', expert: true },
  { id: 'simulator', label: 'Simulator', simulator: true },
];

const CONTENT: Record<DevicePanelTab, ComponentType> = {
  configurations: ConfigurationsTab,
  drivers: DriversTab,
  firmware: FirmwareTab,
  bus: BusTab,
  log: LogTab,
  simulator: SimulatorTab,
};

export default function DevicePanel() {
  const requested = useStore((st) => st.ui.devicePanel);
  const expert = useExpert();
  const simulator = useStore((st) => Boolean(st.device.hello?.caps.includes('sim')));
  const tabs = TABS.filter((t) => (!t.expert || expert) && (!t.simulator || simulator));
  const current = tabs.find((t) => t.id === requested)?.id ?? 'configurations';
  const Content = CONTENT[current];
  const close = () => void act('ui.navigate', { panel: null });

  return (
    <Drawer open onOpenChange={(open) => !open && close()} title="Device">
      <header className={s.head}>
        <div className={s.titleRow}>
          <DeviceTitle />
          <div className={s.titleActions}>
            <DisconnectButton />
            <IconButton label="Close" shortcut="Esc" icon={<X size={16} strokeWidth={1.5} />} onClick={close} />
          </div>
        </div>
        <nav className={s.tabs} role="tablist" aria-label="Device panel">
          {tabs.map((t) => (
            <button key={t.id} type="button" role="tab" className={s.tab} aria-selected={t.id === current} onClick={() => void act('ui.navigate', { panel: t.id })}>
              {t.label}
            </button>
          ))}
        </nav>
      </header>
      <div className={s.body} role="tabpanel">
        <Content />
      </div>
    </Drawer>
  );
}

const LINK_LABEL: Record<TransportKind, string> = { usb: 'USB', ble: 'Bluetooth', sim: 'Simulator' };

function DeviceTitle() {
  const hello = useStore((st) => st.device.hello);
  const kind = useStore((st) => st.connection.kind);
  const link = kind ? LINK_LABEL[kind] : 'Not connected';
  return (
    <div>
      <h2 className="title">{hello?.name ?? 'Device'}</h2>
      <p className={s.subtitle}>{hello ? `${link} · CaznicOS ${hello.fw}` : link}</p>
    </div>
  );
}

/**
 * Ends the connection and returns to the Connect screen (Configure, to connect again in one click). With unsaved edits
 * it asks first: the device drops its preview 10 s later, the app keeps the edits as a draft (device/drafts.ts).
 */
function DisconnectButton() {
  const unsaved = useUnsaved();
  const preview = useStore((st) => Boolean(st.device.sys?.preview));
  const disconnect = async () => {
    if (unsaved || preview) {
      const ok = await askUser({
        title: 'Disconnect with unsaved changes?',
        body: 'The device runs your changes as a preview and goes back to the stored configuration 10 s after you disconnect. The app keeps them as a draft for the next connection. Apply them first to keep them on the device.',
        confirm: 'Disconnect',
      });
      if (!ok) return;
    }
    showView('configure');
    await act('connection.disconnect', {});
  };
  return (
    <Button size="s" onClick={() => void disconnect()}>
      Disconnect
    </Button>
  );
}
