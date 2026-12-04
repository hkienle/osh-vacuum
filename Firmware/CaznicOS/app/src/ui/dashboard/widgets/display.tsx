/**
 * `display`: a mirror of what the device shows on a display. Monochrome displays send their view (screen, menu or
 * note), drawn here with the device's own code; the RGB matrix sends its pixels.
 */
import s from './widgets.module.css';
import { useLiveDisplay } from '../../../state/live';
import { useStore } from '../../../state/store';
import { Screen } from '../../components';
import type { CompositeProps } from './registry';

const BLANK = { on: false, mode: 'screen' } as const;

export function DisplayWidget({ card }: CompositeProps) {
  const frame = useLiveDisplay(card.node);
  const size = useStore((st) => st.catalog.index.get(card.type)?.driver?.display);
  if (frame?.px && frame.w) return <PixelScreen px={frame.px} width={frame.w} />;
  if (size && (frame?.ui || !frame?.lines)) return <Screen view={frame?.ui ?? BLANK} width={size.width} height={size.height} />;
  return <LinesScreen lines={frame?.lines ?? []} bar={frame?.bar} />;
}

/** Firmware that sends four lines and a bar instead of its view. */
function LinesScreen({ lines, bar }: { lines: string[]; bar: number | null | undefined }) {
  return (
    <div className={s.screen} aria-label="Display content">
      {[0, 1, 2, 3].map((i) => (
        <span key={i} className={s.screenLine}>
          {lines[i] || ' '}
        </span>
      ))}
      {bar != null && (
        <span className={s.screenBar}>
          <span style={{ width: `${Math.max(0, Math.min(100, bar))}%` }} />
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
