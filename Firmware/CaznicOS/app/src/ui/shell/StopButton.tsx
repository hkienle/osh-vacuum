/** STOP: always at the far right of the header. Latched: solid red "STOPPED · RESET". Active faults are named next to it. */
import s from './shell.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { Tooltip } from '../components';
import { INFO } from '../strings';
import { faultLabel } from '../faults';

export function StopButton() {
  const online = useStore((st) => st.connection.status === 'ready');
  const safety = useStore((st) => st.device.sys?.safety);
  const stopped = Boolean(safety?.stopped);
  const faults = safety?.faults ?? [];

  return (
    <>
      {faults.length > 0 && (
        <Tooltip content={faults.map((f) => faultLabel(f).clears).join('\n')}>
          <span className={s.fault}>{faults.map((f) => faultLabel(f).name).join(' · ')}</span>
        </Tooltip>
      )}
      <Tooltip content={stopped ? 'Release the stop. Motor and brush stay off until switched on again.' : INFO.stop}>
        <button
          className={s.stop}
          data-latched={stopped}
          disabled={!online}
          onClick={() => void act(stopped ? 'device.reset_stop' : 'device.stop', {})}
        >
          {stopped ? 'STOPPED · RESET' : 'STOP'}
        </button>
      </Tooltip>
    </>
  );
}
