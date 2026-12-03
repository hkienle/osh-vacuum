/** `thermo`: the temperature next to a vertical tube filled to its place in the range. */
import s from './widgets.module.css';
import { useLiveValue } from '../../../state/live';
import { Readout } from '../../components';
import { fractionOf, portText, type PortWidgetProps } from './shared';

export function ThermoWidget({ item, prominent, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const fraction = fractionOf(item.port, typeof value === 'number' ? value : null);
  return (
    <div className={s.row}>
      <span className={s.tube} role="meter" aria-label={item.port.name} aria-valuenow={fraction === null ? undefined : Math.round(fraction * 100)}>
        <span className={s.tubeFill} style={{ height: `${(fraction ?? 0) * 100}%` }} />
      </span>
      <Readout label={caption ? item.port.name : undefined} value={portText(item.port, value)} unit={item.port.unit} size={prominent ? 'l' : 'm'} />
    </div>
  );
}
