/** `value`: the number with its unit. The default widget. */
import { useLiveValue } from '../../../state/live';
import { Readout } from '../../components';
import { portText, type PortWidgetProps } from './shared';

export function ValueWidget({ item, prominent, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  return <Readout label={caption ? item.port.name : undefined} value={portText(item.port, value)} unit={item.port.unit} size={prominent ? 'l' : 'm'} />;
}
