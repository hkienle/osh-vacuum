/**
 * `dial`: a knob with a pointer (rotary encoders). With a range the pointer sweeps 300°; without one (endless
 * encoder positions) each step turns it 15°, so turning the real knob turns the drawn one.
 */
import s from './widgets.module.css';
import { useLiveValue } from '../../../state/live';
import { Readout } from '../../components';
import { fractionOf, portText, type PortWidgetProps } from './shared';

const STEP_DEG = 15;

export function DialWidget({ item, prominent, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const number = typeof value === 'number' ? value : null;
  const fraction = fractionOf(item.port, number);
  const angle = fraction !== null ? -150 + fraction * 300 : number !== null ? number * STEP_DEG : 0;
  return (
    <div className={s.row}>
      <svg className={s.dial} viewBox="0 0 40 40" aria-hidden>
        <circle className={s.track} cx={20} cy={20} r={16} />
        <line className={s.pointer} x1={20} y1={20} x2={20} y2={7} transform={`rotate(${angle} 20 20)`} data-invalid={number === null} />
      </svg>
      <Readout label={caption ? item.port.name : undefined} value={portText(item.port, value)} unit={item.port.unit} size={prominent ? 'l' : 'm'} />
    </div>
  );
}
