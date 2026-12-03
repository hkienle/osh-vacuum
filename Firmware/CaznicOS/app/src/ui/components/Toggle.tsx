import s from './controls.module.css';

interface Props {
  on: boolean;
  onChange(on: boolean): void;
  disabled?: boolean;
  'aria-label'?: string;
}

/** A physical-looking on/off switch. */
export function Toggle({ on, onChange, disabled, ...aria }: Props) {
  return (
    <button
      type="button"
      role="switch"
      aria-checked={on}
      aria-label={aria['aria-label']}
      data-on={on}
      disabled={disabled}
      className={s.toggle}
      onClick={() => onChange(!on)}
    />
  );
}
