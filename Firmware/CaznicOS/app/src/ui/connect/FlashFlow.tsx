/**
 * Flashing the bundled firmware (PLAN §7.8). The same flow drives the web (esptool-js) and the native flasher:
 * choose Update or Erase everything → pick the port → write with progress → reset → connect.
 * The browser asks for the port with its own chooser; the desktop app lists the boards here.
 * The manual bootloader steps are always shown, because automatic reset is not guaranteed on every computer.
 */
import { useCallback, useEffect, useState } from 'react';
import s from './connect.module.css';
import { Button, Dialog, Meter, Select } from '../components';
import { act, run } from '../../api';
import { useFlash } from '../../state/flash';
import { getProvider } from '../../device/transports';
import { usePlatform } from '../platform-context';
import { toAppError } from '../../protocol/errors';
import type { DeviceHint, FirmwareManifest, FlashProgress } from '../../platform';

export const STAGE_LABEL: Record<FlashProgress['stage'], string> = {
  connect: 'Connecting to the chip',
  detect: 'Checking the chip',
  erase: 'Erasing',
  write: 'Writing',
  verify: 'Verifying',
  reset: 'Restarting',
  done: 'Done',
};

/** The flash dialog, mounted once for the whole app; opened with `openFlashDialog()` or by a flash an AI started. */
export function FlashHost() {
  const open = useFlash((st) => (st.dialog || st.running) && !st.inline);
  return <FlashFlow open={open} onOpenChange={(next) => useFlash.setState({ dialog: next })} />;
}

function FlashFlow({ open, onOpenChange }: { open: boolean; onOpenChange(open: boolean): void }) {
  const platform = usePlatform();
  const flash = useFlash();
  /** undefined while it loads, null when this build of the app carries no firmware. */
  const [manifest, setManifest] = useState<FirmwareManifest | null | undefined>(undefined);
  const [erase, setErase] = useState(false);
  const ports = usePorts(open && !flash.running);

  useEffect(() => {
    if (open) void platform.flasher?.manifest().then(setManifest, () => setManifest(null));
    // Reset only when the dialog opens, never while a flash runs. Every opening starts at Update, never at Erase.
    if (open && !useFlash.getState().running) {
      useFlash.setState({ progress: null, error: null });
      setErase(false);
    }
  }, [open, platform]);

  const done = flash.progress?.stage === 'done';
  // The dialog shows a failure itself, so no error toast on top.
  const start = () =>
    void run('firmware.flash', { erase, ...(ports.chosen ? { port: ports.chosen } : {}) }).catch((error: unknown) => {
      if (!useFlash.getState().error) useFlash.setState({ error: toAppError(error).message });
    });
  const ready = Boolean(manifest) && (!ports.listable || Boolean(ports.chosen));
  const connect = () => {
    onOpenChange(false);
    void act('connection.connect', { transport: 'usb' });
  };

  return (
    <Dialog
      open={open}
      onOpenChange={(next) => !flash.running && onOpenChange(next)}
      title={manifest ? `Install CaznicOS ${manifest.version}` : 'Install CaznicOS'}
      description="For the Caznic main board V2: an ESP32-S3 with 8 MB of octal PSRAM and 16, 8 or 4 MB flash (such as N8R8 or N16R8), detected when installing. Other chips are refused."
      actions={
        done ? (
          <Button variant="primary" onClick={connect}>Connect</Button>
        ) : (
          <>
            <Button disabled={flash.running} onClick={() => onOpenChange(false)}>Cancel</Button>
            <Button variant={erase ? 'danger' : 'primary'} disabled={flash.running || !ready} onClick={start}>
              {erase ? 'Erase and install' : 'Install'}
            </Button>
          </>
        )
      }
    >
      {!flash.running && !done && (
        <div className={s.choices} role="radiogroup" aria-label="What to keep">
          <Choice selected={!erase} onSelect={() => setErase(false)} title="Update" text="Keeps configurations, drivers and settings." />
          <Choice selected={erase} onSelect={() => setErase(true)} title="Erase everything" text="Blank or broken board, or a clean start." />
        </div>
      )}

      {!flash.running && !done && ports.listable && <PortPicker {...ports} />}

      {manifest === null && !flash.running && (
        <span className={s.flashError} role="alert">
          {platform.kind === 'desktop'
            ? 'This copy of the app has no firmware built in, so it cannot install one. Build the firmware and the app again (npm run firmware:build, then npm run build:desktop).'
            : 'The firmware could not be loaded. Check the internet connection and open this dialog again.'}
        </span>
      )}

      {(flash.running || flash.progress) && (
        <div className={s.progress} aria-live="polite">
          <span className="label">{STAGE_LABEL[flash.progress?.stage ?? 'connect']}</span>
          <Meter fraction={flash.progress?.fraction ?? 0} tone={done ? undefined : 'accent'} label="Progress" />
          {flash.progress?.message && <span className="muted">{flash.progress.message}</span>}
        </div>
      )}

      {flash.error && <span className={s.flashError} role="alert">{flash.error}</span>}

      {!done && (
        <div>
          <span className="label">If the board is not found</span>
          <ol className={s.manual}>
            <li>Hold BOOT on the board.</li>
            <li>Press and release RESET.</li>
            <li>Release BOOT, then install again and pick the port.</li>
          </ol>
        </div>
      )}
    </Dialog>
  );
}

interface Ports {
  /** True where the app lists ports itself (desktop). */
  listable: boolean;
  /** Boards found; null while searching. */
  found: DeviceHint[] | null;
  chosen: string;
  choose(id: string): void;
  refresh(): void;
}

/** The USB boards to flash, found when the dialog opens. The first one is preselected. */
function usePorts(active: boolean): Ports {
  const provider = getProvider('usb');
  const listable = Boolean(provider?.list);
  const [found, setFound] = useState<DeviceHint[] | null>(null);
  const [chosen, choose] = useState('');

  const refresh = useCallback(() => {
    if (!provider?.list) return;
    setFound(null);
    void provider.list().then(
      (boards) => {
        setFound(boards);
        choose((current) => (boards.some((b) => b.id === current) ? current : (boards[0]?.id ?? '')));
      },
      () => setFound([]),
    );
  }, [provider]);

  useEffect(() => {
    if (active && listable) refresh();
  }, [active, listable, refresh]);

  return { listable, found, chosen, choose, refresh };
}

function PortPicker({ found, chosen, choose, refresh }: Ports) {
  return (
    <div className={s.port}>
      <span className="label">Board</span>
      {found === null && <span className="muted">Searching…</span>}
      {found?.length === 0 && <span className="muted">No board found. Connect it over USB.</span>}
      {found && found.length > 0 && (
        <Select
          value={chosen}
          options={found.map((b) => ({ value: b.id, label: boardLabel(b) }))}
          onChange={choose}
          keepCase
          aria-label="Board"
        />
      )}
      <Button size="s" disabled={found === null} onClick={refresh}>
        Search again
      </Button>
    </div>
  );
}

/** "ESP32-S3 · usbmodem2101": the kind and the port, without the serial number (the MAC), which tells nobody which
 *  board it is. macOS's /dev/cu. prefix is the same for every board and dropped too. */
export function boardLabel(board: DeviceHint): string {
  return `${board.label} · ${board.id.replace(/^\/dev\/cu\./, '')}`;
}

function Choice({ selected, onSelect, title, text }: { selected: boolean; onSelect(): void; title: string; text: string }) {
  return (
    <button type="button" role="radio" aria-checked={selected} className={s.choice} data-selected={selected} onClick={onSelect}>
      <span className={`label ${s.choiceTitle}`}>{title}</span>
      <span className="muted">{text}</span>
    </button>
  );
}
