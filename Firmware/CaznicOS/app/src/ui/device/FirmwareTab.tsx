/**
 * Firmware (PLAN §7.8, §9.5): the version on the device against the one bundled with this app, the update, what the
 * device reports about itself, restart (normal or safe mode) and erasing everything.
 */
import { useState } from 'react';
import s from './device.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import { useExpert, useHasControl, useQuery } from '../hooks';
import { Badge, Button } from '../components';
import { FlashFlow } from '../connect/FlashFlow';

export function FirmwareTab() {
  return (
    <>
      <FirmwareVersions />
      <DeviceFacts />
      <Restart />
      <Erase />
    </>
  );
}

function FirmwareVersions() {
  const fw = useStore((st) => st.device.hello?.fw);
  const info = useQuery('firmware.info', {}, fw);
  const [flashing, setFlashing] = useState(false);
  const data = info.data;
  const blocked = !data ? null : !data.bundled ? 'No firmware is bundled with this app.' : data.flashing.ok ? null : (data.flashing.reason ?? 'Flashing is not available here.');

  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <h3 className="label">Firmware</h3>
        {data && (data.update_available ? <Badge tone="accent">update available</Badge> : data.device && data.device === data.bundled && <Badge tone="ok" dot>up to date</Badge>)}
      </div>
      {info.error && <p className={s.error}>{info.error}</p>}
      <dl className={s.facts}>
        <dt className="label">On the device</dt>
        <dd>{data?.device ? `CaznicOS ${data.device}` : '--'}</dd>
        <dt className="label">In this app</dt>
        <dd>{data?.bundled ? `CaznicOS ${data.bundled}` : 'none'}</dd>
      </dl>
      <div className={s.actions}>
        <Button variant={data?.update_available ? 'primary' : 'default'} disabled={!data || Boolean(blocked)} onClick={() => setFlashing(true)}>
          {data?.update_available ? `Update to ${data.bundled}` : 'Flash firmware…'}
        </Button>
      </div>
      {data && <p className={s.note}>{blocked ?? 'Flashing keeps configurations, drivers and device settings. It needs a USB cable.'}</p>}
      <FlashFlow open={flashing} onOpenChange={setFlashing} />
    </section>
  );
}

function DeviceFacts() {
  const hello = useStore((st) => st.device.hello);
  const expert = useExpert();
  if (!hello) return null;
  return (
    <section className={s.section}>
      <h3 className="label">Device</h3>
      {hello.safe_mode && (
        <p className={s.error}>Safe mode: no configuration runs. {hello.boot_note ?? 'Restart normally once the cause is fixed.'}</p>
      )}
      <dl className={s.facts}>
        <dt className="label">Name</dt>
        <dd>{hello.name}</dd>
        <dt className="label">Board</dt>
        <dd>{hello.board}</dd>
        {expert && (
          <>
            {hello.build && (
              <>
                <dt className="label">Build</dt>
                <dd>{hello.build}</dd>
              </>
            )}
            {hello.mac && (
              <>
                <dt className="label">MAC</dt>
                <dd>{hello.mac}</dd>
              </>
            )}
            <dt className="label">Protocol</dt>
            <dd>{hello.proto}</dd>
            <dt className="label">Config formats</dt>
            <dd>{hello.cfg_formats.join(', ')}</dd>
            <dt className="label">Capabilities</dt>
            <dd>{hello.caps.join(' ') || '--'}</dd>
          </>
        )}
      </dl>
    </section>
  );
}

function Restart() {
  const control = useHasControl();
  return (
    <section className={s.section}>
      <h3 className="label">Restart</h3>
      <div className={s.actions}>
        <Button disabled={!control} onClick={() => void act('device.reboot', { mode: 'normal' })}>
          Restart
        </Button>
        <Button disabled={!control} onClick={() => void act('device.reboot', { mode: 'safe' })}>
          Restart in safe mode
        </Button>
      </div>
      <p className={s.note}>Safe mode starts without running a configuration, to recover from one that misbehaves.</p>
    </section>
  );
}

function Erase() {
  const control = useHasControl();
  return (
    <section className={s.section}>
      <h3 className="label">Erase</h3>
      <div className={s.actions}>
        <Button variant="danger" disabled={!control} onClick={() => void act('device.factory_reset', {})}>
          Erase everything…
        </Button>
      </div>
      <p className={s.note}>Removes all configurations, installed drivers and device settings. Export what you want to keep first.</p>
    </section>
  );
}
