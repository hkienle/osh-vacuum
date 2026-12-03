/** `toggle`: an on/off state as a lamp and a word (the default for bool ports). */
import s from './widgets.module.css';
import { Caption, useBool, type PortWidgetProps } from './shared';

export function ToggleWidget({ item, caption }: PortWidgetProps) {
  const on = useBool(item.key);
  return (
    <div className={s.stack}>
      <Caption port={item.port} show={caption} />
      <span className={s.lamp} data-on={on === true} data-invalid={on === null}>
        <span className={s.lampDot} />
        <span className="value">{on === null ? '--' : on ? 'ON' : 'OFF'}</span>
      </span>
    </div>
  );
}
