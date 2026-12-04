/** `slider`: where a physical slider or potentiometer stands, as a knob on a track. */
import s from './widgets.module.css';
import { useLiveValue } from '../../../state/live';
import { Readout } from '../../components';
import { fractionOf, meterProps, portText, type PortWidgetProps } from './shared';

export function SliderWidget({ item, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const fraction = fractionOf(item.port, typeof value === 'number' ? value : null);
  return (
    <div className={s.stack}>
      <Readout label={caption ? item.port.name : undefined} value={portText(item.port, value)} unit={item.port.unit} />
      <span className={s.sliderTrack} {...meterProps(item.port, value)}>
        {fraction !== null && <span className={s.sliderKnob} style={{ left: `${fraction * 100}%` }} />}
      </span>
    </div>
  );
}
