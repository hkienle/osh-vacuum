/**
 * `big_value` (Dashboard value block): one wired value as a large, calm number with its unit, and below it what it
 * shows ("Battery · Current"). Unit and decimals are the block's own, else those of the wired source.
 */
import { useRef, type CSSProperties } from 'react';
import s from './blocks.module.css';
import { formatNumber } from '../../format';
import { useNumber } from './shared';
import { useInputFormat } from './wired';
import type { CompositeProps } from './registry';

export function BigValueWidget({ card }: CompositeProps) {
  const format = useInputFormat(card.node, 'value');
  const value = useNumber(`${card.node}.value`);
  const text = value === null ? null : formatNumber(value, format.decimals);
  return (
    <div className={s.hero}>
      <HeroNumber text={text} unit={format.unit} />
      <span className={s.heroSource} title={format.label ?? undefined}>
        {format.label ?? 'Nothing wired into Value'}
      </span>
    </div>
  );
}

interface HeroNumberProps {
  /** Formatted value, null while there is none ("--"). */
  text: string | null;
  unit: string;
  /** Largest font size in pixels. */
  max?: number;
}

/**
 * A number as large as the card allows, up to `max`. The size follows the widest text this widget has shown, so it
 * does not breathe while the value moves between 9.9 and 10.0.
 */
export function HeroNumber({ text, unit, max = 64 }: HeroNumberProps) {
  const widest = useRef(3);
  widest.current = Math.max(widest.current, (text ?? '--').length);
  const style = {
    '--hero-chars': widest.current * 0.6,
    '--hero-unit': unit ? `${unit.length * 9 + 8}px` : '0px',
    '--hero-max': `${max}px`,
  } as CSSProperties;
  return (
    <span className={s.heroValue} style={style} data-invalid={text === null}>
      <span className={s.heroDigits}>{text ?? '--'}</span>
      {unit && <span className={s.heroUnit}>{unit}</span>}
    </span>
  );
}
