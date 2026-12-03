/** `spark`: the number with a line of its last 10 seconds. */
import s from './widgets.module.css';
import { live, useLiveValue } from '../../../state/live';
import { Readout } from '../../components';
import { portText, type PortWidgetProps } from './shared';

const SECONDS = 10;
const W = 120;
const H = 28;

/** SVG points of the samples, scaled to the box; gaps (invalid samples) are dropped. */
export function sparkPoints(t: number[], v: number[], now: number): string {
  const finite = v.filter(Number.isFinite);
  if (finite.length < 2) return '';
  const min = Math.min(...finite);
  const max = Math.max(...finite);
  const span = max - min || 1;
  return t
    .map((time, i) => [time, v[i]!] as const)
    .filter(([, value]) => Number.isFinite(value))
    .map(([time, value]) => `${(W - ((now - time) / (SECONDS * 1000)) * W).toFixed(1)},${(H - 2 - ((value - min) / span) * (H - 4)).toFixed(1)}`)
    .join(' ');
}

export function SparkWidget({ item, prominent, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const now = performance.now();
  const history = live.history(item.key, SECONDS, now);
  return (
    <div className={s.stack}>
      <Readout label={caption ? item.port.name : undefined} value={portText(item.port, value)} unit={item.port.unit} size={prominent ? 'l' : 'm'} />
      <svg className={s.spark} viewBox={`0 0 ${W} ${H}`} preserveAspectRatio="none" aria-hidden>
        <polyline className={s.sparkLine} points={sparkPoints(history.t, history.v, now)} />
      </svg>
    </div>
  );
}
