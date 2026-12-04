/** `imu`: a cube tilted by the sensor's pitch and roll (and yaw when the driver has it), with the angles below. */
import s from './widgets.module.css';
import { formatNumber } from '../../format';
import { useNumber } from './shared';
import type { CompositeProps } from './registry';

const FACES = ['front', 'back', 'right', 'left', 'top', 'bottom'] as const;

export function ImuWidget({ card }: CompositeProps) {
  const pitch = useNumber(card.composite?.ports.pitch);
  const roll = useNumber(card.composite?.ports.roll);
  const yaw = useNumber(card.composite?.ports.yaw);
  const valid = pitch !== null && roll !== null;
  const transform = `rotateX(${-(pitch ?? 0)}deg) rotateZ(${roll ?? 0}deg) rotateY(${yaw ?? 0}deg)`;
  const angle = (label: string, value: number | null) => `${label} ${value === null ? '--' : formatNumber(value, 0)}°`;
  return (
    <div className={s.imu}>
      <div className={s.scene} data-invalid={!valid} aria-hidden>
        <div className={s.cube} style={{ transform }}>
          {FACES.map((face) => (
            <span key={face} className={s.face} data-face={face} />
          ))}
        </div>
      </div>
      <span className={`value ${s.angles}`}>
        {[angle('pitch', pitch), angle('roll', roll), ...(card.composite?.ports.yaw ? [angle('yaw', yaw)] : [])].join('  ')}
      </span>
    </div>
  );
}
