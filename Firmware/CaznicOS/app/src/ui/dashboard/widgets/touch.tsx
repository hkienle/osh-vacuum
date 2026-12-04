/** `touch`: a single touch pad, filled while touched. */
import s from './widgets.module.css';
import { Caption, useBool, type PortWidgetProps } from './shared';

export function TouchWidget({ item, caption }: PortWidgetProps) {
  const on = useBool(item.key);
  return (
    <div className={s.stack}>
      <Caption port={item.port} show={caption} />
      <span className={s.pad} data-on={on === true} data-invalid={on === null} role="img" aria-label={on ? 'Touched' : 'Not touched'} />
    </div>
  );
}
