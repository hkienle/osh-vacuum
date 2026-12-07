/** Text, colour and number-list inputs. They commit on blur or Enter, never on every keystroke. */
import { useEffect, useRef, useState, type KeyboardEvent } from 'react';
import { Plus, X } from 'lucide-react';
import s from './controls.module.css';
import { cx } from '../cx';
import { NumberField } from './NumberField';

interface TextFieldProps {
  value: string;
  /** Called with a valid, changed draft. A promise that resolves to false (refused) puts the stored value back. */
  onChange(value: string): unknown;
  maxLength?: number | undefined;
  placeholder?: string;
  size?: 'm' | 's';
  disabled?: boolean;
  invalid?: boolean;
  /** Rejects a draft before committing; return a message to show it as invalid. */
  validate?(value: string): string | null;
  /** Hears the draft's problem (or null) as it changes, to show the message next to the field. */
  onProblem?(problem: string | null): void;
  'aria-label'?: string;
  className?: string;
}

/** Single-line text. Escape, an invalid draft and a refused value restore the stored value. */
export function TextField({ value, onChange, maxLength, placeholder, size = 'm', disabled, invalid, validate, onProblem, className, ...aria }: TextFieldProps) {
  const [draft, setDraft] = useState(value);
  const stored = useRef(value);
  stored.current = value;
  useEffect(() => setDraft(value), [value]);
  const problem = validate?.(draft) ?? null;
  useEffect(() => onProblem?.(problem), [problem, onProblem]);

  const commit = () => {
    if (problem || draft === value) {
      setDraft(value);
      return;
    }
    const result = onChange(draft);
    if (result instanceof Promise) void result.then((ok) => ok === false && setDraft(stored.current));
  };

  const onKeyDown = (e: KeyboardEvent<HTMLInputElement>) => {
    if (e.key === 'Enter') e.currentTarget.blur();
    if (e.key === 'Escape') {
      setDraft(value);
      requestAnimationFrame(() => (e.target as HTMLInputElement).blur());
    }
  };

  return (
    <input
      className={cx(s.input, size === 's' && s.small, className)}
      value={draft}
      maxLength={maxLength}
      placeholder={placeholder}
      disabled={disabled}
      aria-label={aria['aria-label']}
      aria-invalid={invalid || Boolean(problem)}
      title={problem ?? undefined}
      onChange={(e) => setDraft(e.target.value)}
      onBlur={commit}
      onKeyDown={onKeyDown}
      spellCheck={false}
    />
  );
}

/** Colour as swatch plus hex text ("#RRGGBB"). */
export function ColorField({ value, onChange, disabled, size = 'm' }: { value: string; onChange(v: string): void; disabled?: boolean; size?: 'm' | 's' }) {
  const hex = /^#[0-9a-f]{6}$/i.test(value) ? value : '#000000';
  return (
    <span className={s.color} data-size={size}>
      <input type="color" className={s.swatch} value={hex} disabled={disabled} aria-label="Pick a colour" onChange={(e) => onChange(e.target.value.toUpperCase())} />
      <TextField
        value={hex.toUpperCase()}
        onChange={(v) => onChange(v.toUpperCase())}
        size={size}
        disabled={disabled}
        maxLength={7}
        validate={(v) => (/^#[0-9a-f]{6}$/i.test(v) ? null : 'Use #RRGGBB')}
        className={s.colorText}
        aria-label="Colour as hex"
      />
    </span>
  );
}

interface ListFieldProps {
  value: number[];
  onChange(value: number[]): void;
  min?: number | undefined;
  max?: number | undefined;
  unit?: string | undefined;
  /** At most this many entries (levels: 8). */
  maxItems?: number;
  disabled?: boolean;
}

/** A list of numbers as chips, e.g. speed levels [30] [60] [100] [+]. */
export function ListField({ value, onChange, min, max, unit, maxItems = 8, disabled }: ListFieldProps) {
  const set = (index: number, next: number) => onChange(value.map((v, i) => (i === index ? next : v)));
  const remove = (index: number) => onChange(value.filter((_, i) => i !== index));
  const add = () => onChange([...value, Math.min(max ?? Infinity, (value[value.length - 1] ?? 0) + 10)]);
  return (
    <span className={s.list}>
      {value.map((v, i) => (
        <span key={i} className={s.chip}>
          <NumberField value={v} onChange={(next) => set(i, next)} min={min} max={max} unit={unit} size="s" disabled={disabled} aria-label={`Entry ${i + 1}`} />
          {value.length > 1 && (
            <button type="button" className={s.chipRemove} aria-label={`Remove entry ${i + 1}`} disabled={disabled} onClick={() => remove(i)}>
              <X size={12} strokeWidth={1.5} />
            </button>
          )}
        </span>
      ))}
      {value.length < maxItems && (
        <button type="button" className={cx(s.button, s.small, s.icon, s.quiet)} aria-label="Add entry" disabled={disabled} onClick={add}>
          <Plus size={14} strokeWidth={1.5} />
        </button>
      )}
    </span>
  );
}
