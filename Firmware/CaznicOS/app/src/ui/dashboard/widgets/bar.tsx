/** `bar`: the number over a horizontal bar of the port's range (humidity, distance). */
import s from './widgets.module.css';
import { useLiveValue } from '../../../state/live';
import { Meter, Readout } from '../../components';
import { fractionOf, meterProps, portText, type PortWidgetProps } from './shared';

export function BarWidget({ item, prominent, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const fraction = fractionOf(item.port, typeof value === 'number' ? value : null);
  return (
    <div className={s.stack}>
      <Readout label={caption ? item.port.name : undefined} value={portText(item.port, value)} unit={item.port.unit} size={prominent ? 'l' : 'm'} />
      <Meter fraction={fraction} aria={meterProps(item.port, value)} />
    </div>
  );
}
