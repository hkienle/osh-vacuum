/** Battery voltage and estimated charge in the header. */
import s from './shell.module.css';
import { useStore } from '../../state/store';
import { Cells, Tooltip } from '../components';
import { batteryEstimate } from '../battery';

export function BatteryChip() {
  const bat = useStore((st) => st.device.sys?.bat);
  const cellsSetting = useStore((st) => st.device.settings?.protect.cells);
  const cellMin = useStore((st) => st.device.settings?.protect.cell_min_v ?? 3.0);
  if (!bat || bat.v === null) return null;
  const estimate = batteryEstimate(bat.v, cellsSetting, cellMin);
  if (!estimate) {
    return (
      <span className={`value muted ${s.battery}`}>
        {bat.v.toFixed(1)}
        <span className="unit">V</span>
      </span>
    );
  }
  return (
    <Tooltip content={`${bat.v.toFixed(1)} V · ${estimate.cells} cells · ${(bat.v / estimate.cells).toFixed(2)} V per cell${bat.i !== null ? ` · ${bat.i.toFixed(1)} A` : ''}`}>
      <span className={s.battery}>
        <span className={`value ${s.batteryVolts}`}>
          {bat.v.toFixed(1)}
          <span className="unit">V</span>
        </span>
        <span className={s.batteryCells}>
          <Cells count={4} on={Math.ceil(estimate.fraction * 4)} label="Battery" />
        </span>
        <span className="value">
          {Math.round(estimate.fraction * 100)}
          <span className="unit">%</span>
        </span>
      </span>
    </Tooltip>
  );
}
