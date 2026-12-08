import { useEffect, useRef } from 'react';
import { Slider as RadixSlider } from 'radix-ui';
import s from './controls.module.css';
import { useHeld } from './held';

interface Props {
  value: number | undefined;
  /** Once per drag (when it ends) and once per keyboard step. */
  onChange(value: number): void;
  /** The value while a drag is under way (null when none is), for a number shown beside the slider. */
  onDrag?(value: number | null): void;
  min: number;
  max: number;
  step?: number | undefined;
  disabled?: boolean;
  'aria-label'?: string;
}

/** Thin track with a square thumb. Always shown next to a NumberField with the exact value. */
export function Slider({ value, onChange, onDrag, min, max, step, disabled, ...aria }: Props) {
  const held = useHeld(value);
  /** The value when the drag began: one passed on live meanwhile may already have come back as `value`. */
  const from = useRef<number | undefined>(undefined);
  useEffect(() => onDrag?.(held.held), [held.held, onDrag]);
  return (
    <RadixSlider.Root
      className={s.slider}
      value={[held.shown ?? min]}
      min={min}
      max={max}
      step={step ?? (max - min >= 20 ? 1 : (max - min) / 100)}
      disabled={disabled}
      onValueChange={([next]) => {
        if (next === undefined) return;
        if (from.current === undefined) from.current = value;
        held.move(next);
      }}
      onValueCommit={([next]) => {
        const start = from.current ?? value;
        from.current = undefined;
        held.end();
        if (next !== undefined && next !== start) onChange(next);
      }}
    >
      <RadixSlider.Track className={s.sliderTrack}>
        <RadixSlider.Range className={s.sliderRange} />
      </RadixSlider.Track>
      <RadixSlider.Thumb className={s.sliderThumb} aria-label={aria['aria-label']} />
    </RadixSlider.Root>
  );
}
