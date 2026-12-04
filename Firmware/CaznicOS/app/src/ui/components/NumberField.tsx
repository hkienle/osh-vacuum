import { useEffect, useRef, useState, type KeyboardEvent, type PointerEvent } from 'react';
import s from './controls.module.css';
import { cx } from '../cx';
import { clamp, decimalsFor, formatNumber } from '../format';
import { useHeld } from './held';

interface Props {
  value: number | undefined;
  onChange(value: number): void;
  min?: number | undefined;
  max?: number | undefined;
  step?: number | undefined;
  unit?: string | undefined;
  decimals?: number | undefined;
  size?: 'm' | 's';
  disabled?: boolean;
  invalid?: boolean;
  'aria-label'?: string;
  className?: string;
}

/** Pixels of horizontal drag per step while scrubbing. */
const PX_PER_STEP = 4;
/** Movement below this is a click (start typing), not a scrub. */
const DRAG_THRESHOLD = 3;

/**
 * A number with unit. Drag sideways to scrub (Shift = fine), click to type, arrow keys to step (Shift = ×10).
 * Values are clamped to the range; a thin bar at the bottom shows where the value sits in its range. A scrub sends
 * its value when the pointer is let go; each arrow step sends at once.
 */
export function NumberField(props: Props) {
  const { onChange, min, max, unit, size = 'm', disabled, invalid, className } = props;
  const step = props.step ?? defaultStep(min, max);
  const decimals = props.decimals ?? decimalsFor(step);
  const [editing, setEditing] = useState(false);
  const [draft, setDraft] = useState('');
  const drag = useRef<{ x: number; start: number; moved: boolean; to: number } | null>(null);
  const scrub = useHeld(props.value);
  const value = scrub.shown;

  /** Scrubbing and arrows snap to the step; typed values are kept as typed (only clamped). */
  const bound = (next: number, snap = true) => clamp(snap ? Number((Math.round(next / step) * step).toFixed(decimals)) : next, min, max);
  const commit = (next: number, snap = true) => {
    const bounded = bound(next, snap);
    if (bounded !== props.value) onChange(bounded);
  };

  const onPointerDown = (e: PointerEvent<HTMLDivElement>) => {
    if (disabled || editing || e.button !== 0) return;
    e.currentTarget.setPointerCapture(e.pointerId);
    drag.current = { x: e.clientX, start: value ?? 0, moved: false, to: value ?? 0 };
  };

  const onPointerMove = (e: PointerEvent<HTMLDivElement>) => {
    const d = drag.current;
    if (!d) return;
    const dx = e.clientX - d.x;
    if (!d.moved && Math.abs(dx) < DRAG_THRESHOLD) return;
    d.moved = true;
    const fine = e.shiftKey ? 0.1 : 1;
    d.to = bound(d.start + Math.round((dx / PX_PER_STEP) * fine) * step);
    scrub.move(d.to);
  };

  const onPointerUp = () => {
    const d = drag.current;
    drag.current = null;
    if (d && !d.moved) startEditing();
    else if (d) {
      scrub.end();
      commit(d.to);
    }
  };

  const startEditing = () => {
    if (disabled) return;
    setDraft(value === undefined ? '' : formatNumber(value, decimals));
    setEditing(true);
  };

  const finishEditing = (apply: boolean) => {
    setEditing(false);
    const parsed = Number(draft.replace(',', '.'));
    if (apply && draft.trim() !== '' && Number.isFinite(parsed)) commit(parsed, false);
  };

  const onKeyDown = (e: KeyboardEvent) => {
    if (editing) {
      if (e.key === 'Enter') finishEditing(true);
      if (e.key === 'Escape') finishEditing(false);
      return;
    }
    const factor = e.shiftKey ? 10 : 1;
    if (e.key === 'ArrowUp' || e.key === 'ArrowRight') commit((value ?? 0) + step * factor);
    else if (e.key === 'ArrowDown' || e.key === 'ArrowLeft') commit((value ?? 0) - step * factor);
    else if (e.key === 'Enter' || /^[\d.,-]$/.test(e.key)) {
      startEditing();
      if (e.key !== 'Enter') setDraft(e.key);
    } else return;
    e.preventDefault();
  };

  const fill = min !== undefined && max !== undefined && value !== undefined && max > min ? (clamp(value, min, max) - min) / (max - min) : null;

  return (
    <div
      role="spinbutton"
      tabIndex={disabled ? -1 : 0}
      aria-label={props['aria-label']}
      aria-valuenow={value}
      aria-valuemin={min}
      aria-valuemax={max}
      aria-invalid={invalid}
      aria-disabled={disabled}
      title={min !== undefined && max !== undefined ? `${formatNumber(min, decimals)} – ${formatNumber(max, decimals)}${unit ? ` ${unit}` : ''}` : undefined}
      data-editing={editing}
      data-invalid={invalid}
      data-disabled={disabled}
      className={cx(s.number, size === 's' && s.small, className)}
      onPointerDown={onPointerDown}
      onPointerMove={onPointerMove}
      onPointerUp={onPointerUp}
      onPointerCancel={onPointerUp}
      onDoubleClick={startEditing}
      onKeyDown={onKeyDown}
    >
      {editing ? (
        <AutoFocusInput value={draft} onChange={setDraft} onBlur={() => finishEditing(true)} />
      ) : (
        <span className={s.numberText}>
          {value === undefined ? '--' : formatNumber(value, decimals)}
          {unit && <span className="unit">{unit}</span>}
        </span>
      )}
      {fill !== null && !editing && <span className={s.numberFill} style={{ width: `${fill * 100}%` }} />}
    </div>
  );
}

function AutoFocusInput({ value, onChange, onBlur }: { value: string; onChange(v: string): void; onBlur(): void }) {
  const ref = useRef<HTMLInputElement>(null);
  useEffect(() => {
    ref.current?.focus();
    ref.current?.select();
  }, []);
  return (
    <input
      ref={ref}
      className={s.numberInput}
      inputMode="decimal"
      value={value}
      onChange={(e) => onChange(e.target.value)}
      onBlur={onBlur}
      onPointerDown={(e) => e.stopPropagation()}
    />
  );
}

/** About 200 steps over the range, rounded to 1, 2 or 5 × 10ⁿ; whole numbers for ranges of 20 and more. */
function defaultStep(min?: number, max?: number): number {
  if (min === undefined || max === undefined || max <= min) return 1;
  const raw = (max - min) / 200;
  const magnitude = 10 ** Math.floor(Math.log10(raw));
  const nice = [1, 2, 5, 10].find((n) => n * magnitude >= raw)! * magnitude;
  return max - min >= 20 ? Math.max(1, nice) : nice;
}
