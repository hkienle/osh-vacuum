/** `display`: a mirror of what the device writes to a Qwiic display (4 lines and an optional bar). */
import s from './widgets.module.css';
import { useLiveDisplay } from '../../../state/live';
import type { CompositeProps } from './registry';

export function DisplayWidget({ card }: CompositeProps) {
  const frame = useLiveDisplay(card.node);
  const lines = frame?.lines ?? [];
  return (
    <div className={s.screen} aria-label="Display content">
      {[0, 1, 2, 3].map((i) => (
        <span key={i} className={s.screenLine}>
          {lines[i] || ' '}
        </span>
      ))}
      {frame?.bar != null && (
        <span className={s.screenBar}>
          <span style={{ width: `${Math.max(0, Math.min(100, frame.bar))}%` }} />
        </span>
      )}
    </div>
  );
}
