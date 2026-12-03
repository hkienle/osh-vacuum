/** `touchpad`: one pad per bit of a touch mask (capacitive keypads); touched pads fill. */
import s from './widgets.module.css';
import { useNumber } from './shared';
import type { CompositeProps } from './registry';

const DEFAULT_PADS = 12;

/** Number of pads from the mask port's range ([0, 4095] → 12). */
export function padCount(range: [number, number] | undefined): number {
  if (!range) return DEFAULT_PADS;
  const bits = Math.ceil(Math.log2(range[1] + 1));
  return bits > 0 && bits <= 32 ? bits : DEFAULT_PADS;
}

export function TouchpadWidget({ card }: CompositeProps) {
  const mask = useNumber(card.composite?.ports.mask);
  const count = padCount(card.composite?.descs.mask?.range);
  return (
    <div className={s.pads} data-invalid={mask === null} role="img" aria-label="Touch pads">
      {Array.from({ length: count }, (_, i) => (
        <span key={i} className={s.pad} data-on={mask !== null && (mask & (1 << i)) !== 0}>
          <span className="label">{i}</span>
        </span>
      ))}
    </div>
  );
}
