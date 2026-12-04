import type { ReactNode } from 'react';
import { Flag } from 'lucide-react';
import s from './controls.module.css';
import { InfoDot } from './InfoDot';
import { Tooltip } from './Tooltip';

interface Props {
  label: string;
  /** Up to two sentences for the "i" bubble. */
  info?: string | undefined;
  error?: string | null | undefined;
  /** A muted line under the control: where the value comes from and where it applies ("Set · default 30"). */
  note?: ReactNode;
  /** Label above the control (narrow panels) instead of left of it. */
  stacked?: boolean;
  /** Shows the "pin to Settings" flag. */
  pin?: { pinned: boolean; onToggle(): void } | undefined;
  children: ReactNode;
}

/** Label + control (+ info, + pin flag, + error). The only way parameters are laid out. */
export function Field({ label, info, error, note, stacked, pin, children }: Props) {
  return (
    <div className={s.field} data-stacked={stacked}>
      <span className={s.fieldLabel}>
        <span className={`label ${s.fieldLabelText}`} title={label}>
          {label}
        </span>
        {info && <InfoDot text={info} />}
      </span>
      <span className={s.fieldControl}>
        {children}
        {pin && (
          <Tooltip content={pin.pinned ? 'Shown in Settings. Click to remove.' : 'Show in Settings'}>
            <button type="button" className={s.pin} data-pinned={pin.pinned} aria-pressed={pin.pinned} aria-label="Show in Settings" onClick={pin.onToggle}>
              <Flag size={12} strokeWidth={1.5} fill={pin.pinned ? 'currentColor' : 'none'} />
            </button>
          </Tooltip>
        )}
      </span>
      {error && <span className={s.fieldError}>{error}</span>}
      {note && !error && <span className={s.fieldNote}>{note}</span>}
    </div>
  );
}
