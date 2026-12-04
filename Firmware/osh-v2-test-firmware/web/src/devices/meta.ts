import type { DevState } from '../proto';
import type { Lvl } from '../ui/basic';

export const DEV_ST: Record<DevState, { label: string; lvl: Lvl }> = {
  ok: { label: 'ok', lvl: 'ok' },
  missing: { label: 'fehlt', lvl: 'bad' },
  wrong: { label: 'anderes Gerät', lvl: 'warn' },
  conflict: { label: 'Konflikt', lvl: 'bad' },
  init: { label: 'init', lvl: 'muted' },
  off: { label: 'aus', lvl: 'muted' },
};

export const DISPLAYS = ['ssd1306_64', 'ssd1306_32', 'sh1107'];

export interface MainVal { k: string; label: string; d: number; unit: string }

/** Values shown on the compact tile per device type. */
export const MAIN_VALUES: Record<string, MainVal[]> = {
  neoslider: [{ k: 'pos', label: 'Position', d: 0, unit: '' }],
  sht40: [{ k: 't', label: 'Temp.', d: 1, unit: '°C' }, { k: 'rh', label: 'Feuchte', d: 1, unit: '%rF' }],
  veml7700: [{ k: 'lux', label: 'Licht', d: 1, unit: 'lx' }],
  mpr121: [],
  vl6180x: [{ k: 'mm', label: 'Distanz', d: 0, unit: 'mm' }],
  icm20948: [{ k: 'ax', label: 'ax', d: 2, unit: 'g' }, { k: 'ay', label: 'ay', d: 2, unit: 'g' }, { k: 'az', label: 'az', d: 2, unit: 'g' }],
  st25dv: [],
  encoder: [{ k: 'pos', label: 'Position', d: 0, unit: '' }],
  pcf8574: [],
  lps33hw: [{ k: 'hpa', label: 'Druck', d: 1, unit: 'hPa' }, { k: 't', label: 'Temp.', d: 1, unit: '°C' }],
  pca9546: [{ k: 'ch', label: 'Kanal', d: 0, unit: '' }],
};
