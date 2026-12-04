// Non-I2C attachments that only the UI knows about (stored in localStorage).
import { createStore } from './lib/mini';
import { load, save } from './lib/local';

export interface Attach {
  strip: 'a' | 'b' | 'ab' | 'custom';
  stripN: number;
  ntc: boolean;
  ntcB: number;
  ntcR25: number;
  motType: 'pwm' | 'servo' | 'xiaomi';
  brush: boolean;
  jp60: '3v3' | '5v' | 'none';
}

const DEFAULTS: Attach = { strip: 'ab', stripN: 15, ntc: true, ntcB: 3950, ntcR25: 10000, motType: 'pwm', brush: true, jp60: '3v3' };

export const attach = createStore<Attach>(load('attach', DEFAULTS), (v) => save('attach', v));

export const STRIP_N: Record<Exclude<Attach['strip'], 'custom'>, number> = { a: 10, b: 5, ab: 15 };

export const jp60Text = (j: Attach['jp60']) =>
  j === '3v3' ? 'JP60 3,3 V' : j === '5v' ? 'JP60 5 V' : 'JP60 ohne Kappe';
