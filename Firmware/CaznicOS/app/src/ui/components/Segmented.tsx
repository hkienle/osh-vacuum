import s from './controls.module.css';
import { cx } from '../cx';

export interface SegmentedOption<T extends string | number> {
  value: T;
  label: string;
}

interface Props<T extends string | number> {
  value: T | undefined;
  options: readonly SegmentedOption<T>[];
  onChange(value: T): void;
  size?: 'm' | 's';
  disabled?: boolean;
  /** Labels as written instead of uppercase (hex addresses, units). */
  keepCase?: boolean;
  'aria-label'?: string;
}

/** 2–5 mutually exclusive options (Simple/Expert, short enums, effects). */
export function Segmented<T extends string | number>({ value, options, onChange, size = 'm', disabled, keepCase, ...aria }: Props<T>) {
  return (
    <div role="radiogroup" aria-label={aria['aria-label']} className={cx(s.segmented, size === 's' && s.small)} data-keep-case={keepCase || undefined}>
      {options.map((option) => (
        <button
          key={String(option.value)}
          type="button"
          role="radio"
          aria-checked={option.value === value}
          data-active={option.value === value}
          disabled={disabled}
          className={s.segment}
          onClick={() => option.value !== value && onChange(option.value)}
        >
          {option.label}
        </button>
      ))}
    </div>
  );
}
