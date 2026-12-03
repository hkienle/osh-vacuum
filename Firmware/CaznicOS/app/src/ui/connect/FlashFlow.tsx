/**
 * Flashing the bundled firmware (PLAN §7.8). The same flow drives the web (esptool-js) and the native flasher:
 * choose Update or Erase everything → pick the port → write with progress → reset → connect.
 * The manual bootloader steps are always shown, because automatic reset is not guaranteed on every computer.
 */
import { useEffect, useState } from 'react';
import s from './connect.module.css';
import { Button, Dialog, Meter } from '../components';
import { act } from '../../api';
import { useFlash } from '../../state/flash';
import { usePlatform } from '../platform-context';
import type { FirmwareManifest, FlashProgress } from '../../platform';

const STAGE_LABEL: Record<FlashProgress['stage'], string> = {
  connect: 'Connecting to the chip',
  detect: 'Checking the chip',
  erase: 'Erasing',
  write: 'Writing',
  verify: 'Verifying',
  reset: 'Restarting',
  done: 'Done',
};

export function FlashFlow({ open, onOpenChange }: { open: boolean; onOpenChange(open: boolean): void }) {
  const platform = usePlatform();
  const flash = useFlash();
  const [manifest, setManifest] = useState<FirmwareManifest | null>(null);
  const [erase, setErase] = useState(false);

  useEffect(() => {
    if (open) void platform.flasher?.manifest().then(setManifest);
    if (open && !flash.running) useFlash.setState({ progress: null, error: null });
    // eslint-disable-next-line react-hooks/exhaustive-deps -- reset only when the dialog opens
  }, [open, platform]);

  const done = flash.progress?.stage === 'done';
  const start = () => void act('firmware.flash', { erase });
  const connect = () => {
    onOpenChange(false);
    void act('connection.connect', { transport: 'usb' });
  };

  return (
    <Dialog
      open={open}
      onOpenChange={(next) => !flash.running && onOpenChange(next)}
      title={manifest ? `Install CaznicOS ${manifest.version}` : 'Install CaznicOS'}
      description="For the Caznic main board V2 (ESP32-S3, 16 MB flash). Other boards are refused."
      actions={
        done ? (
          <Button variant="primary" onClick={connect}>Connect</Button>
        ) : (
          <>
            <Button disabled={flash.running} onClick={() => onOpenChange(false)}>Cancel</Button>
            <Button variant={erase ? 'danger' : 'primary'} disabled={flash.running || !manifest} onClick={start}>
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

function Choice({ selected, onSelect, title, text }: { selected: boolean; onSelect(): void; title: string; text: string }) {
  return (
    <button type="button" role="radio" aria-checked={selected} className={s.choice} data-selected={selected} onClick={onSelect}>
      <span className={`label ${s.choiceTitle}`}>{title}</span>
      <span className="muted">{text}</span>
    </button>
  );
}
