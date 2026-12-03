/** `gauge`: a 240° arc filled to the value's place in the range, the number inside. */
import s from './widgets.module.css';
import { useLiveValue } from '../../../state/live';
import { fractionOf, portText, Caption, type PortWidgetProps } from './shared';

const SWEEP = 240;
const R = 26;

/** Point on the gauge circle at `deg` degrees from 12 o'clock, clockwise. */
function point(deg: number): [number, number] {
  const rad = ((deg - 90) * Math.PI) / 180;
  return [32 + R * Math.cos(rad), 32 + R * Math.sin(rad)];
}

function arc(from: number, to: number): string {
  const [x0, y0] = point(from);
  const [x1, y1] = point(to);
  return `M ${x0} ${y0} A ${R} ${R} 0 ${to - from > 180 ? 1 : 0} 1 ${x1} ${y1}`;
}

export function GaugeWidget({ item, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const fraction = fractionOf(item.port, typeof value === 'number' ? value : null) ?? 0;
  const start = -SWEEP / 2;
  const text = portText(item.port, value);
  return (
    <div className={s.stack}>
      <Caption port={item.port} show={caption} />
      <svg className={s.gauge} viewBox="0 0 64 56" role="meter" aria-label={item.port.name} aria-valuenow={Math.round(fraction * 100)}>
        <path className={s.track} d={arc(start, start + SWEEP)} />
        {fraction > 0.001 && <path className={s.fill} d={arc(start, start + SWEEP * fraction)} />}
        <text className={s.gaugeValue} x={32} y={34} textAnchor="middle" data-invalid={text === null}>
          {text ?? '--'}
        </text>
        {item.port.unit && (
          <text className={s.gaugeUnit} x={32} y={46} textAnchor="middle">
            {item.port.unit}
          </text>
        )}
      </svg>
    </div>
  );
}
