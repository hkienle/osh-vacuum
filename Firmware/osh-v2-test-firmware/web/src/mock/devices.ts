// Simulated Qwiic devices for mock mode.

export interface SimDev {
  id: string;
  type: string;
  addr: number;
  mux: number | null;
  name: string;
  mem: Record<string, unknown>; // per-device state (written outputs etc.)
}

/** What is "physically" plugged in for the mock. Key: `${mux ?? 'r'}:${addr}`. */
export const PRESENT: Record<string, string> = {
  'r:68': 'sht40',
  'r:48': 'neoslider',
  'r:61': 'ssd1306_64',
  'r:60': 'ssd1306_32',
  'r:105': 'icm20948',
  'r:90': 'mpr121',
  'r:41': 'vl6180x',
  'r:83': 'st25dv',
  'r:87': 'st25dv-sys',
  'r:54': 'encoder',
  'r:32': 'pcf8574',
  'r:112': 'pca9546',
  '0:16': 'veml7700',
  '1:16': 'veml7700',
  '1:93': 'lps33hw',
};

export function presentType(addr: number, mux: number | null): string | undefined {
  return PRESENT[`r:${addr}`] ?? (mux !== null ? PRESENT[`${mux}:${addr}`] : undefined);
}

const n = (a: number) => (Math.random() - 0.5) * a;
const r2 = (x: number, d = 2) => Math.round(x * 10 ** d) / 10 ** d;

export function devValues(d: SimDev, t: number): Record<string, unknown> {
  switch (d.type) {
    case 'neoslider':
      return { pos: Math.round(512 + 511 * Math.sin(t / 2.5)) };
    case 'sht40':
      return { t: r2(23.4 + 0.3 * Math.sin(t / 20) + n(0.05)), rh: r2(41 + 2 * Math.sin(t / 15) + n(0.2), 1) };
    case 'veml7700': {
      const covered = Math.sin(t / 7) > 0.85;
      const lux = covered ? 3 + n(1) : 320 + 40 * Math.sin(t / 5) + n(5);
      return { lux: r2(lux, 1), als: Math.round(lux * 17), white: Math.round(lux * 21) };
    }
    case 'mpr121': {
      const phase = Math.floor(t * 2) % 30;
      const touch = phase < 12 ? 1 << phase : 0;
      const filt = Array.from({ length: 12 }, (_, i) => Math.round((touch & (1 << i) ? 120 : 210) + n(6)));
      return { touch, filt };
    }
    case 'vl6180x':
      return { mm: Math.round(80 + 60 * Math.sin(t / 2) + n(2)), st: 0, lux: r2(110 + n(4), 1) };
    case 'icm20948': {
      const ax = 0.08 * Math.sin(t / 3) + n(0.01);
      const ay = 0.06 * Math.cos(t / 4) + n(0.01);
      return {
        ax: r2(ax, 3), ay: r2(ay, 3), az: r2(Math.sqrt(Math.max(0, 1 - ax * ax - ay * ay)) + n(0.01), 3),
        gx: r2(n(1.2) + 8 * Math.cos(t / 3), 2), gy: r2(n(1.2) - 6 * Math.sin(t / 4), 2), gz: r2(n(0.8), 2),
        mx: r2(22 + n(1), 1), my: r2(-5 + n(1), 1), mz: r2(-40 + n(1), 1), t: r2(29.5 + n(0.1), 1),
      };
    }
    case 'st25dv':
      return { uid: 'E0022400 1A2B3C4D' };
    case 'encoder': {
      const pos = (d.mem.base as number ?? 0) + Math.round(10 * Math.sin(t / 4));
      return { pos, btn: Math.sin(t * 1.3) > 0.93 };
    }
    case 'pcf8574': {
      const out = (d.mem.out as number) ?? 0xff;
      const in7 = Math.floor(t) % 4 === 0 ? 0 : 0x80;
      return { in: (out & 0x7f) | (out & 0x80 ? in7 : 0) };
    }
    case 'lps33hw':
      return { hpa: r2(1013.2 + 0.4 * Math.sin(t / 30) + n(0.05)), t: r2(24.1 + n(0.05), 1) };
    case 'pca9546':
      return { ch: Math.floor(t * 5) % 4 };
    default:
      return {};
  }
}

export function devAction(d: SimDev, action: string, args: Record<string, unknown>): { ok: boolean; data?: unknown; err?: string } {
  const disp = ['ssd1306_64', 'ssd1306_32', 'sh1107'];
  if (disp.includes(d.type)) {
    if (['text', 'test', 'clear', 'contrast', 'invert'].includes(action)) {
      d.mem[action] = args;
      return { ok: true };
    }
  }
  switch (`${d.type}:${action}`) {
    case 'neoslider:rgb':
    case 'encoder:rgb':
    case 'is31fl3741:test':
    case 'is31fl3741:text':
    case 'is31fl3741:fill':
    case 'is31fl3741:clear':
    case 'is31fl3741:current':
    case 'icm20948:range':
      d.mem[action] = args;
      return { ok: true };
    case 'sht40:heat':
      return { ok: true, data: { t: 31.2 } };
    case 'st25dv:memtest':
      return { ok: true, data: { pass: true, bytes: 256, ms: 412 } };
    case 'encoder:zero':
      d.mem.base = -Math.round(10 * Math.sin(Date.now() / 4000));
      return { ok: true };
    case 'pcf8574:write':
      d.mem.out = Number(args.v) & 0xff;
      return { ok: true };
  }
  return { ok: false, err: `unknown action ${action}` };
}
