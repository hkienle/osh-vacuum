/** Read-only display primitives (PLAN §9.4): Badge, Readout, Meter, Cells, EmptyState, PortGlyph. */
import type { ReactNode } from 'react';
import s from './display.module.css';
import { cx } from '../cx';
import type { PortType } from '../../protocol/messages';

export type Tone = 'neutral' | 'accent' | 'ok' | 'warn' | 'error' | 'solid-error';

export function Badge({ tone = 'neutral', dot, className, children }: { tone?: Tone; dot?: boolean; className?: string | undefined; children: ReactNode }) {
  return (
    <span className={cx(s.badge, className)} data-tone={tone}>
      {dot && <span className={s.dot} />}
      {children}
    </span>
  );
}

interface ReadoutProps {
  label?: string;
  /** Already formatted (fixed decimals), or null/undefined for "no valid value". */
  value: string | null | undefined;
  unit?: string | undefined;
  size?: 'm' | 'l' | 'xl';
  /** Secondary line under the value (e.g. "3.2 A · 77 W"). */
  sub?: ReactNode;
  className?: string;
}

/** Label + big numeral + unit. Numerals are tabular so the width never jumps while updating. */
export function Readout({ label, value, unit, size = 'm', sub, className }: ReadoutProps) {
  const invalid = value === null || value === undefined || value === '--';
  return (
    <div className={cx(s.readout, className)}>
      {label && <span className="label">{label}</span>}
      <span className={s.readoutValue} data-size={size} data-invalid={invalid}>
        {invalid ? '--' : value}
        {unit && <span className={s.readoutUnit}>{unit}</span>}
      </span>
      {sub && <span className={s.readoutSub}>{sub}</span>}
    </div>
  );
}

/** What a level says to a screen reader when its caller knows more than the fraction: range, unit, no reading. */
export type MeterAria =
  | { role: 'meter'; 'aria-label': string; 'aria-valuemin': number; 'aria-valuemax': number; 'aria-valuenow': number; 'aria-valuetext': string }
  | { role: 'img'; 'aria-label': string };

/** Horizontal bar, `fraction` 0..1. */
export function Meter({ fraction, tone, label, aria }: { fraction: number | null | undefined; tone?: 'accent' | 'warn' | 'error'; label?: string; aria?: MeterAria }) {
  const f = fraction === null || fraction === undefined || !Number.isFinite(fraction) ? 0 : Math.max(0, Math.min(1, fraction));
  const spoken = aria ?? { role: 'meter', 'aria-label': label, 'aria-valuenow': Math.round(f * 100), 'aria-valuemin': 0, 'aria-valuemax': 100 };
  return (
    <div className={s.meter} data-tone={tone} {...spoken}>
      <div className={s.meterFill} style={{ width: `${f * 100}%` }} />
    </div>
  );
}

/** Discrete cells, like a hardware level indicator (battery, LED bar). */
export function Cells({ count, on, label }: { count: number; on: number; label?: string }) {
  return (
    <div className={s.cells} role="meter" aria-label={label} aria-valuenow={on} aria-valuemin={0} aria-valuemax={count}>
      {Array.from({ length: count }, (_, i) => (
        <span key={i} className={s.cell} data-on={i < on} />
      ))}
    </div>
  );
}

/** One line and one action. */
export function EmptyState({ text, action }: { text: string; action?: ReactNode }) {
  return (
    <div className={s.empty}>
      <span>{text}</span>
      {action}
    </div>
  );
}

/** Port type glyph: num ●, bool ◆, color ■, text ▬ (filled when a bool is true or the port is connected). */
export function PortGlyph({ type, filled, className }: { type: PortType; filled?: boolean; className?: string }) {
  return <span className={cx(s.glyph, className)} data-type={type} data-filled={Boolean(filled)} aria-hidden />;
}
