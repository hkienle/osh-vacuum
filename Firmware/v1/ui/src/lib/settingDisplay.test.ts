import { describe, expect, it } from 'vitest';
import { formatSettingDisplayValue } from './settingDisplay';

describe('formatSettingDisplayValue', () => {
  it('formats temperature with degree unit', () => {
    expect(formatSettingDisplayValue('temp_lim', 45)).toBe('45 °C');
    expect(formatSettingDisplayValue('temp_lim', 0)).toBe('Off');
  });

  it('formats time-based settings in minutes', () => {
    expect(formatSettingDisplayValue('sleep_tmr', 10)).toBe('10 min');
    expect(formatSettingDisplayValue('auto_off', 5)).toBe('5 min');
    expect(formatSettingDisplayValue('auto_off', 0)).toBe('Off');
  });

  it('formats percent-based settings', () => {
    expect(formatSettingDisplayValue('disp_contrast', 20)).toBe('20 %');
    expect(formatSettingDisplayValue('led_dim', 5)).toBe('5 %');
  });
});
