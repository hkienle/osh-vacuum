import { Slider as RadixSlider } from 'radix-ui';
import s from './controls.module.css';

interface Props {
  value: number | undefined;
  onChange(value: number): void;
  min: number;
  max: number;
  step?: number | undefined;
  disabled?: boolean;
  'aria-label'?: string;
}

/** Thin track with a square thumb. Always shown next to a NumberField with the exact value. */
export function Slider({ value, onChange, min, max, step, disabled, ...aria }: Props) {
  return (
    <RadixSlider.Root
      className={s.slider}
      value={[value ?? min]}
      min={min}
      max={max}
      step={step ?? (max - min >= 20 ? 1 : (max - min) / 100)}
      disabled={disabled}
      onValueChange={([next]) => next !== undefined && onChange(next)}
    >
      <RadixSlider.Track className={s.sliderTrack}>
        <RadixSlider.Range className={s.sliderRange} />
      </RadixSlider.Track>
      <RadixSlider.Thumb className={s.sliderThumb} aria-label={aria['aria-label']} />
    </RadixSlider.Root>
  );
}
