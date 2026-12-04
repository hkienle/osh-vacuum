/** `color`: a colour swatch with its hex value (colour sensors, colour ports). */
import s from './widgets.module.css';
import { useLiveValue } from '../../../state/live';
import { Caption, type PortWidgetProps } from './shared';

export function ColorWidget({ item, caption }: PortWidgetProps) {
  const value = useLiveValue(item.key);
  const hex = typeof value === 'string' && /^#[0-9a-f]{6}$/i.test(value) ? value.toUpperCase() : null;
  return (
    <div className={s.stack}>
      <Caption port={item.port} show={caption} />
      <span className={s.row}>
        <span className={s.swatch} style={hex ? { background: hex } : undefined} data-invalid={hex === null} />
        <span className="value">{hex ?? '--'}</span>
      </span>
    </div>
  );
}
