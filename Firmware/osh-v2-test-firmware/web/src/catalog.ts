import type { DevGroup, DevType } from './proto';

// Fallback for `dev.types` (used by the mock and when the backend does not answer). Same content as PROTOCOL.md.
const r = (a: number, b: number) => Array.from({ length: b - a + 1 }, (_, i) => a + i);

export const DEV_TYPES: DevType[] = [
  { type: 'ssd1306_64', name: 'OLED 1.3" 128×64', group: 'display', addr: 0x3d, addrs: [0x3d, 0x3c] },
  { type: 'ssd1306_32', name: 'OLED 0.91" 128×32', group: 'display', addr: 0x3c, addrs: [0x3c] },
  { type: 'sh1107', name: 'OLED 1.12" 128×128', group: 'display', addr: 0x3d, addrs: [0x3d, 0x3c] },
  { type: 'neoslider', name: 'NeoSlider', group: 'input', addr: 0x30, addrs: r(0x30, 0x3f) },
  { type: 'is31fl3741', name: 'RGB-Matrix 13×9', group: 'led', addr: 0x30, addrs: [0x30, 0x31, 0x32, 0x33] },
  { type: 'sht40', name: 'SHT40', group: 'sensor', addr: 0x44, addrs: [0x44] },
  { type: 'veml7700', name: 'VEML7700', group: 'sensor', addr: 0x10, addrs: [0x10] },
  { type: 'mpr121', name: 'MPR121', group: 'input', addr: 0x5a, addrs: r(0x5a, 0x5d) },
  { type: 'vl6180x', name: 'VL6180X', group: 'sensor', addr: 0x29, addrs: [0x29] },
  { type: 'icm20948', name: 'ICM-20948', group: 'sensor', addr: 0x69, addrs: [0x69, 0x68] },
  { type: 'st25dv', name: 'ST25DV16K', group: 'sensor', addr: 0x53, addrs: [0x53] },
  { type: 'encoder', name: 'Rotary Encoder', group: 'input', addr: 0x36, addrs: r(0x36, 0x3d) },
  { type: 'pcf8574', name: 'PCF8574', group: 'bus', addr: 0x20, addrs: r(0x20, 0x27) },
  { type: 'lps33hw', name: 'LPS33HW', group: 'sensor', addr: 0x5d, addrs: [0x5d, 0x5c] },
  { type: 'pca9546', name: 'PCA9546 Mux', group: 'bus', addr: 0x70, addrs: r(0x70, 0x77) },
];

export const GROUPS: { key: DevGroup; label: string }[] = [
  { key: 'sensor', label: 'Sensoren' },
  { key: 'display', label: 'Displays' },
  { key: 'input', label: 'Eingabe' },
  { key: 'led', label: 'LEDs' },
  { key: 'bus', label: 'Bus' },
];

const GROUP_ALIASES: Record<string, DevGroup> = {
  sensor: 'sensor', sensors: 'sensor', sensoren: 'sensor',
  display: 'display', displays: 'display',
  input: 'input', eingabe: 'input',
  led: 'led', leds: 'led',
  bus: 'bus',
};

/** Accepts whatever `dev.types` returns and normalizes it; falls back to DEV_TYPES per field. */
export function normalizeTypes(raw: unknown): DevType[] {
  if (!Array.isArray(raw) || raw.length === 0) return DEV_TYPES;
  return raw.map((t: Record<string, unknown>) => {
    const known = DEV_TYPES.find((d) => d.type === t.type);
    const addrs = Array.isArray(t.addrs) ? (t.addrs as unknown[]).map(parseAddr) : known?.addrs ?? [];
    return {
      type: String(t.type),
      name: String(t.name ?? known?.name ?? t.type),
      group: GROUP_ALIASES[String(t.group ?? '').toLowerCase()] ?? known?.group ?? 'sensor',
      addr: t.addr != null ? parseAddr(t.addr) : addrs[0] ?? known?.addr ?? 0,
      addrs: addrs.length ? addrs : known?.addrs ?? [],
    };
  });
}

export function parseAddr(a: unknown): number {
  if (typeof a === 'number') return a;
  const s = String(a);
  return s.startsWith('0x') || s.startsWith('0X') ? parseInt(s, 16) : parseInt(s, 10);
}

// ---------- Components (Komponenten tab) ----------

export interface CompDef { key: string; label: string; pins?: string; tests: string[] }

// `tests`: test names from `bk.tests` (fixed names, see PROTOCOL.md). Tacho is covered by `motorsignal`.
export const COMPONENTS: CompDef[] = [
  { key: 'bat', label: 'Akku', pins: 'INA237 · 0x45', tests: ['akku'] },
  { key: 'sw', label: 'Schalter', pins: 'IO1 IO3 IO42 IO45', tests: ['schalter'] },
  { key: 'btn', label: 'Taster', pins: 'IO14 IO15 IO21 IO0', tests: ['taster'] },
  { key: 'led', label: 'Status-LEDs', pins: 'IO38 · D23 · D28', tests: ['status_leds'] },
  { key: 'ws', label: 'LED-Leiste', pins: 'IO41 · J60', tests: ['led_leiste'] },
  { key: 'ntc', label: 'NTC', pins: 'IO4 · J53', tests: ['ntc'] },
  { key: 'temp', label: 'Temperaturen', tests: ['temperaturen'] },
  { key: 'motsig', label: 'Motorsignal', pins: 'IO17 IO18 · J61', tests: ['motorsignal'] },
  { key: 'tacho', label: 'Tacho', pins: 'IO16 · J61.4', tests: ['motorsignal'] },
  { key: 'mot', label: 'Motor', pins: 'IO42 · J20', tests: ['motor'] },
  { key: 'brush', label: 'Bürste', pins: 'IO45 · J22', tests: ['buerste'] },
  { key: 'i2c', label: 'I2C-Bus', pins: 'IO8 IO9', tests: ['i2c'] },
  { key: 'exp', label: 'Erweiterung J40', pins: 'J40', tests: ['j40'] },
  { key: 'sys', label: 'System', pins: 'ESP32-S3', tests: ['system'] },
];

export const devTestCandidates = (id: string) => [`dev:${id}`];

export const hex2 = (a: number) => '0x' + a.toString(16).toUpperCase().padStart(2, '0');

// ---------- Extensions: manufacturer products ----------

/** Adafruit product page for a product number. */
export const afUrl = (af: number) => `https://www.adafruit.com/product/${af}`;

export interface Product { af: number; title: string; what: string; alt?: { af: number; title: string }[] }

/** Adafruit breakout per device type: product number, shop title, one short line what it does. */
export const PRODUCTS: Record<string, Product> = {
  ssd1306_64: { af: 938, title: 'Monochrome 1.3" 128x64 OLED', what: 'Display 128×64, einfarbig' },
  ssd1306_32: { af: 4440, title: 'Monochrome 0.91" 128x32 OLED', what: 'Display 128×32, einfarbig' },
  sh1107: { af: 5297, title: 'Monochrome 1.12" 128x128 OLED', what: 'Display 128×128, einfarbig' },
  neoslider: { af: 5295, title: 'NeoSlider I2C QT Slide Potentiometer', what: 'Schieberegler, 4 NeoPixel' },
  is31fl3741: { af: 5201, title: 'IS31FL3741 13x9 PWM RGB LED Matrix', what: 'RGB-LED-Matrix 13×9' },
  sht40: { af: 4885, title: 'Sensirion SHT40 Temperature & Humidity', what: 'Temperatur, Luftfeuchte' },
  veml7700: { af: 4162, title: 'VEML7700 Lux Sensor', what: 'Umgebungslicht', alt: [{ af: 5378, title: 'VEML7700, rechtwinklig' }] },
  mpr121: { af: 1982, title: 'MPR121 12-Key Capacitive Touch Sensor', what: '12 Touch-Pads' },
  vl6180x: { af: 3316, title: 'VL6180X Time of Flight Distance Sensor', what: 'Abstand (ToF), Licht' },
  icm20948: { af: 4554, title: 'ICM-20948 9-DoF IMU', what: 'Beschleunigung, Gyro, Magnetfeld' },
  st25dv: { af: 4701, title: 'ST25DV16K I2C RFID EEPROM', what: 'NFC-Tag, EEPROM' },
  encoder: { af: 5880, title: 'I2C Stemma QT Rotary Encoder with Encoder', what: 'Drehgeber, Taster, NeoPixel' },
  pcf8574: { af: 5545, title: 'PCF8574 I2C GPIO Expander', what: '8 GPIO-Pins' },
  lps33hw: { af: 4414, title: 'LPS33HW Water Resistant Pressure Sensor', what: 'Luftdruck, Temperatur' },
  pca9546: { af: 5664, title: 'PCA9546 4-Channel I2C Multiplexer', what: 'I2C-Multiplexer, 4 Kanäle' },
};

/** Passive Qwiic parts: no driver, no address, only listed for reference. */
export const PASSIVE: { af: number; name: string; title: string; what: string }[] = [
  { af: 5625, name: 'Qwiic-Hub', title: 'Qwiic / Stemma QT 5 Port Hub', what: 'Verteiler, 5 Ports' },
  { af: 5961, name: 'Qwiic-Breakout', title: 'Qwiic / Stemma QT Breakout Board', what: 'Bus auf Stiftleiste' },
  { af: 5649, name: 'Level Booster', title: 'QT 3V to 5V Level Booster', what: 'Bus auf 5 V anheben' },
];
