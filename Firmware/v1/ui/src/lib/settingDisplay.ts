import type { SettingEnumOption } from '@/types/settings';

/** Human-readable value with units for the settings stepper / slider. */
export function formatSettingDisplayValue(
  key: string,
  value: number,
  enumOptions?: SettingEnumOption[],
): string {
  if (enumOptions?.length) {
    const match = enumOptions.find((o) => o.value === value);
    if (match) {
      return match.label;
    }
  }

  switch (key) {
    case 'auto_off':
      return value === 0 ? 'Off' : `${value} min`;
    case 'temp_lim':
      return value === 0 ? 'Off' : `${value} °C`;
    case 'sleep_tmr':
      return `${value} min`;
    case 'spd_step':
    case 'min_duty':
    case 'max_duty':
    case 'led_dim':
    case 'led_on':
    case 'disp_contrast':
      return `${value} %`;
    case 'bat_cells':
      return `${value}S`;
    case 'trig_mode':
      return value === 0 ? 'Hold to run' : 'Double-press latch';
    case 'btn_rev':
      return value === 0 ? 'Normal' : 'Swapped';
    case 'led_rev':
      return value === 0 ? 'Normal' : 'Reversed';
    case 'mtr_type':
      return value === 1 ? 'Xiaomi G' : 'Generic (PWM)';
    default:
      return String(value);
  }
}
