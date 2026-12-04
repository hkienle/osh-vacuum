/**
 * STOP: always at the far right of the header, and above any dialog (`data-stop`, see components/Dialog.tsx): STOP
 * always wins. Latched: solid red "STOPPED · RESET". Active faults are named next to it.
 */
import { useEffect, useRef } from 'react';
import s from './shell.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { Tooltip } from '../components';
import { INFO } from '../strings';
import { faultLabel } from '../faults';

const RESET_GUARD_MS = 1000;

export function StopButton() {
  const online = useStore((st) => st.connection.status === 'ready');
  const safety = useStore((st) => st.device.sys?.safety);
  const stopped = Boolean(safety?.stopped);
  const faults = safety?.faults ?? [];
  // A second, panicked click right after STOP must not release it: the button only resets after a moment.
  const latchedAt = useRef(0);
  useEffect(() => {
    if (stopped) latchedAt.current = Date.now();
  }, [stopped]);
  const click = () => {
    if (!stopped) void act('device.stop', {});
    else if (Date.now() - latchedAt.current >= RESET_GUARD_MS) void act('device.reset_stop', {});
  };

  return (
    <>
      {faults.length > 0 && (
        <Tooltip content={faults.map((f) => faultLabel(f).clears).join('\n')}>
          <span className={s.fault}>{faults.map((f) => faultLabel(f).name).join(' · ')}</span>
        </Tooltip>
      )}
      <Tooltip content={stopped ? 'Release the stop. Motor and brush stay off until switched on again.' : INFO.stop}>
        <button className={s.stop} data-stop data-latched={stopped} disabled={!online} onClick={click}>
          {/* Latched, a narrow header sets the two words on two lines so the tabs keep their room. */}
          {stopped ? (
            <>
              <span className={s.stopWord}>STOPPED</span>
              <span className={s.stopSep}> · </span>
              <span className={s.stopWord}>RESET</span>
            </>
          ) : (
            'STOP'
          )}
        </button>
      </Tooltip>
    </>
  );
}
