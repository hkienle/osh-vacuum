/** `display`: a mirror of what the device shows on a Qwiic display: 4 lines and an optional bar, or pixels. */
import s from './widgets.module.css';
import { useLiveDisplay } from '../../../state/live';
import type { CompositeProps } from './registry';

export function DisplayWidget({ card }: CompositeProps) {
  const frame = useLiveDisplay(card.node);
  if (frame?.px && frame.w) return <PixelScreen px={frame.px} width={frame.w} />;
  const lines = frame?.lines ?? [];
  return (
    <div className={s.screen} aria-label="Display content">
      {[0, 1, 2, 3].map((i) => (
        <span key={i} className={s.screenLine}>
          {lines[i] || ' '}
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

const DARK = '000000';

/** A pixel display (the RGB matrix): one dot per pixel in its colour, unlit ones faint. */
function PixelScreen({ px, width }: { px: string; width: number }) {
  const colors = px.match(/[0-9A-F]{6}/gi) ?? [];
  const lit = colors.filter((c) => c !== DARK).length;
  return (
    <div className={s.matrix} style={{ gridTemplateColumns: `repeat(${width}, 1fr)` }} role="img" aria-label={`Matrix, ${lit} of ${colors.length} pixels lit`}>
      {colors.map((c, i) => (
        <span key={i} className={s.matrixPx} style={c === DARK ? undefined : { background: `#${c}` }} />
      ))}
    </div>
  );
}
