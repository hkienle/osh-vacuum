// In-browser simulator of backend + board. Speaks the same JSON lines as `/ws`.
import type { TransportFactory } from '../net/client';
import type {
  BleDevice, DevEntry, Link, MotMode, Request, StatMode, StepRow, Tel, VacCfg, XiaomiLevel,
} from '../proto';
import { INA_ADDR } from '../proto';
import { DEV_TYPES, GROUPS } from '../catalog';
import { conflictMap } from '../lib/conflicts';
import { devAction, devValues, presentType, PRESENT, type SimDev } from './devices';

type Emit = (obj: unknown) => void;
type Res = { ok: boolean; data?: unknown; warn?: string[]; err?: string };

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));
const n = (a: number) => (Math.random() - 0.5) * a;
const r3 = (x: number) => Math.round(x * 1000) / 1000;

interface TestStep { step: string; ask?: string; wait?: 'btn'; ms?: number; failRate?: number }

// Fixed test names (PROTOCOL.md).
const TESTS: { name: string; label: string; needs: 'bat' | 'usb' | 'any'; steps: TestStep[] }[] = [
  { name: 'system', label: 'System', needs: 'any', steps: [{ step: 'N16R8 erkannt' }, { step: 'Reset-Grund' }] },
  { name: 'schalter', label: 'Schalter', needs: 'any', steps: [{ step: '3V3_EXT' }, { step: '5V_EXT' }, { step: 'MOT' }, { step: 'BRUSH' }] },
  { name: 'akku', label: 'Akku / INA237', needs: 'any', steps: [{ step: 'INA-ID 0x5449' }, { step: 'Spannung plausibel' }, { step: 'Alarmleitung', ms: 1500 }] },
  { name: 'taster', label: 'Taster', needs: 'any', steps: [
    { step: 'TRIG', ask: 'TRIG drücken', wait: 'btn' }, { step: 'PLUS', ask: 'PLUS drücken', wait: 'btn' },
    { step: 'MINUS', ask: 'MINUS drücken', wait: 'btn' }, { step: 'BOOT', ask: 'BOOT drücken', wait: 'btn' },
  ] },
  { name: 'status_leds', label: 'Status-LEDs', needs: 'any', steps: [{ step: 'STAT blinkt', ask: 'Blinkt D2 (weiß)?' }, { step: 'MAIN/SEC', ask: 'Leuchten D23 und D28?' }] },
  { name: 'led_leiste', label: 'LED-Leiste', needs: 'any', steps: [{ step: 'R G B W', ms: 4000 }, { step: 'Sichtprüfung', ask: 'Alle LEDs rot, grün, blau, weiß in richtiger Reihenfolge?' }] },
  { name: 'ntc', label: 'NTC', needs: 'any', steps: [{ step: 'NTC plausibel' }] },
  { name: 'temperaturen', label: 'Temperaturen', needs: 'any', steps: [{ step: 'Chip' }, { step: 'INA' }, { step: 'NTC' }] },
  { name: 'motorsignal', label: 'Motorsignal + Tacho', needs: 'usb', steps: [{ step: 'UART-Loopback 2→3', failRate: 0.3 }, { step: 'Tacho-Loopback 2→4' }] },
  { name: 'motor', label: 'Motor', needs: 'bat', steps: [{ step: 'Sanftanlauf', ms: 1500 }, { step: 'Strom je Stufe', ms: 2500 }] },
  { name: 'buerste', label: 'Bürste', needs: 'bat', steps: [{ step: 'Strom plausibel' }] },
  { name: 'i2c', label: 'I2C-Bus', needs: 'any', steps: [{ step: 'SDA/SCL high' }, { step: 'INA auf 0x45' }] },
  { name: 'j40', label: 'Erweiterung J40', needs: 'any', steps: [{ step: 'SPI MOSI↔MISO' }, { step: 'UART0 TX↔RX' }, { step: 'GPIO CS↔IO2', failRate: 1 }] },
];

export class Sim {
  private timers: ReturnType<typeof setInterval>[] = [];
  private t0 = Date.now();
  private link: Link = 'none';
  private bleName: string | null = null;
  private rssi = -58;
  // board
  private sw = { '3v3ext': true, '5vext': false, mot: false, brush: false };
  private stat: StatMode = 'off';
  private brushPwm: { hz: number; duty: number } | null = null;
  private flt = false;
  private fltN = 0;
  private btn = { trig: false, plus: false, minus: false, boot: false };
  private btnN = { trig: 0, plus: 0, minus: 0, boot: 0 };
  private rpm = 0;
  private ppr = 2;
  private motsig = { mode: 'off' as MotMode, freq: 1000, duty: 0, us: 1000, hz: 50, baud: 9600, fmt: '8E1', level: 'off' as XiaomiLevel, rx: 0, tx: 0, err: 0 };
  private safety = { ocp: true, link: true, ocp_a: 20 };
  private ws = { n: 15, bright: 30 };
  private i2cHz = 400000;
  private vac = { on: false, run: false, stage: 0 };
  private vacCfg: VacCfg = { trig: 'toggle', out: 'pwm', stages: [30, 55, 80], brush: false, uv: 19.8, ot: 60, ws: true };
  private cells = 6;
  private ntc = { b: 3950, r25: 10000 };
  private acc = { ah: 0, wh: 0, vmin: Infinity, vmax: -Infinity, imax: 0 };
  private devs: SimDev[] = [
    { id: 'mux', type: 'pca9546', addr: 0x70, mux: null, name: 'Mux', mem: {} },
    { id: 'sht40', type: 'sht40', addr: 0x44, mux: null, name: 'SHT40', mem: {} },
    { id: 'imu', type: 'icm20948', addr: 0x69, mux: null, name: 'IMU', mem: {} },
    { id: 'slider', type: 'neoslider', addr: 0x30, mux: null, name: 'NeoSlider', mem: {} },
    { id: 'oled', type: 'ssd1306_64', addr: 0x3d, mux: null, name: 'OLED 1.3"', mem: {} },
    { id: 'lux1', type: 'veml7700', addr: 0x10, mux: 0, name: 'Lux gerade', mem: {} },
    { id: 'touch', type: 'mpr121', addr: 0x5a, mux: null, name: 'Touch', mem: {} },
    { id: 'enc', type: 'encoder', addr: 0x37, mux: null, name: 'Encoder', mem: {} },
    { id: 'pcf', type: 'pcf8574', addr: 0x20, mux: null, name: 'PCF8574', mem: { out: 0xff } },
  ];
  private runN = 0;
  private answers = new Map<number, (ok: boolean) => void>();
  private waitBtn: { run: number; btn: string } | null = null;
  private lastReport = '';
  private uartTimer = 0;
  private stageTimer = 0;
  private aborted = false;
  private busy = false;

  constructor(private emit: Emit) {
    this.timers.push(setInterval(() => this.tick(), 100));
    this.timers.push(setInterval(() => this.devTick(), 200));
    this.timers.push(setInterval(() => this.ambient(), 9000));
  }

  stop() {
    this.timers.forEach(clearInterval);
  }

  private now() {
    return (Date.now() - this.t0) / 1000;
  }

  // ---------- periodic ----------

  private tick() {
    const dt = 0.1;
    // motor physics
    let target = 0;
    if (this.sw.mot) {
      const m = this.motsig;
      if (m.mode === 'pwm') target = m.duty * 300;
      if (m.mode === 'servo') target = Math.max(0, Math.min(1, (m.us - 1000) / 1000)) * 30000;
      if (m.mode === 'xiaomi') target = { off: 0, eco: 15000, mid: 22000, boost: 30000 }[m.level];
    }
    this.rpm += (target - this.rpm) * Math.min(1, dt / 0.6);
    if (this.rpm < 5) this.rpm = 0;
    // vacuum stage cycling
    if (this.vac.on && this.vac.run) {
      this.stageTimer += dt;
      if (this.stageTimer > 6) {
        this.stageTimer = 0;
        this.pressBtn('plus');
        this.vac.stage = (this.vac.stage % this.vacCfg.stages.length) + 1;
        this.applyVacStage();
      }
    }
    // UART traffic in xiaomi / uart mode
    if (this.sw.mot && (this.motsig.mode === 'xiaomi' || this.motsig.mode === 'uart')) {
      this.uartTimer += dt;
      if (this.uartTimer > 1) {
        this.uartTimer = 0;
        const lvl = this.motsig.level;
        this.motsig.tx++;
        this.emit({ t: 'evt', src: 'uart', dir: 'tx', hex: '55AA0520' + { off: '00', eco: '01', mid: '02', boost: '03' }[lvl] + 'D7FF' });
        this.motsig.rx++;
        this.emit({
          t: 'evt', src: 'uart', dir: 'rx', hex: '55AA0A2101' + Math.round(this.rpm).toString(16).padStart(4, '0').toUpperCase() + '00C8F1',
          dec: { rpm: Math.round(this.rpm), v: 24.0, err: 0 },
        });
      }
    }
    if (this.link === 'none') return;
    if (this.link === 'ble' && Math.round(this.now() * 10) % 2) return; // 5 Hz
    this.emit(this.tel());
  }

  private tel(): Tel {
    const ina = this.sw['3v3ext'];
    const motI = this.sw.mot ? 0.15 + (this.rpm / 30000) ** 2 * 11 : 0;
    const brushI = this.sw.brush ? 1.3 : this.brushPwm ? (1.3 * this.brushPwm.duty) / 100 : 0;
    const i = Math.max(0, motI + brushI + n(0.02));
    const v = 24.15 - this.acc.ah * 0.4 - i * 0.045 + n(0.02);
    if (ina) {
      this.acc.ah += (i * 0.1) / 3600;
      this.acc.wh += (i * v * 0.1) / 3600;
      this.acc.vmin = Math.min(this.acc.vmin, v);
      this.acc.vmax = Math.max(this.acc.vmax, v);
      this.acc.imax = Math.max(this.acc.imax, i);
    }
    const cell = v / this.cells;
    const ntcT = 24.8 + (this.rpm / 30000) * 6 + n(0.1);
    const ntcR = this.ntc.r25 * Math.exp(this.ntc.b * (1 / (ntcT + 273.15) - 1 / 298.15));
    const hz = (this.rpm / 60) * this.ppr;
    const nu = <T,>(x: T) => (ina ? x : null);
    return {
      t: 'tel', ms: Date.now() - this.t0,
      bat: {
        v: nu(r3(v)), i: nu(r3(i)), p: nu(Math.round(v * i * 10) / 10), ah: nu(r3(this.acc.ah)), wh: nu(Math.round(this.acc.wh * 100) / 100),
        src: 'bat', cells: this.cells, cell: nu(r3(cell)), soc: nu(Math.round(Math.max(0, Math.min(100, ((cell - 3.3) / 0.9) * 100)))),
        vmin: nu(Number.isFinite(this.acc.vmin) ? r3(this.acc.vmin) : null), vmax: nu(Number.isFinite(this.acc.vmax) ? r3(this.acc.vmax) : null),
        imax: nu(r3(this.acc.imax)),
      },
      temp: {
        ntc: ina ? Math.round(ntcT * 10) / 10 : null, ntc_r: ina ? Math.round(ntcR) : null, ntc_st: ina ? 'ok' : 'off',
        ina: ina ? Math.round((27.1 + n(0.2)) * 10) / 10 : null, chip: Math.round((38.5 + n(0.4)) * 10) / 10,
      },
      sw: { ...this.sw, stat: this.stat },
      brush_pwm: this.brushPwm,
      flt: this.flt, flt_n: this.fltN,
      btn: { ...this.btn },
      tacho: { rpm: Math.round(this.rpm), hz: Math.round(hz * 10) / 10, ppr: this.ppr },
      motsig: { ...this.motsig },
      safety: { ...this.safety },
      ws: { ...this.ws },
      i2c: { hz: this.i2cHz, err: 0, ina },
      vac: { ...this.vac, phase: this.vac.run ? 'run' : this.vac.on ? 'arming' : 'idle' },
      btn_n: { ...this.btnN },
      usb: this.link === 'usb',
      ble: this.link === 'ble',
    };
  }

  private devState(d: SimDev): DevEntry['st'] {
    if (!this.sw['3v3ext']) return 'off';
    if (conflictMap(this.devs)[d.id]) return 'conflict';
    const p = presentType(d.addr, d.mux);
    if (!p) return 'missing';
    return p === d.type ? 'ok' : 'wrong';
  }

  private devTick() {
    if (this.link === 'none') return;
    const t = this.now();
    for (const d of this.devs) {
      const st = this.devState(d);
      this.emit({ t: 'dev', id: d.id, st, v: st === 'ok' ? devValues(d, t) : {} });
    }
  }

  private ambient() {
    if (this.link === 'none') return;
    const r = Math.random();
    if (r < 0.3) {
      this.emit({ t: 'cmdlog', src: 'cli', req: { cmd: 'state' }, res: { ok: true, data: { tel: '…' } }, ts: Date.now() / 1000 });
    } else if (r < 0.45) {
      this.emit({ t: 'cmdlog', src: 'mcp', req: { cmd: 'state' }, res: { ok: true }, ts: Date.now() / 1000 });
    } else if (r < 0.7) {
      this.emit({ t: 'log', lvl: 'i', msg: `heap ${210 + Math.round(n(10))} kB frei` });
    }
    if (this.link === 'ble') this.rssi = Math.round(-60 + n(10));
  }

  private pressBtn(name: keyof Sim['btn']) {
    this.btnN[name]++;
    this.btn[name] = true;
    this.emit({ t: 'evt', src: 'btn', name, down: true, n: this.btnN[name] });
    if (this.waitBtn && this.waitBtn.btn === name) {
      const f = this.answers.get(this.waitBtn.run);
      this.answers.delete(this.waitBtn.run);
      this.waitBtn = null;
      f?.(true);
    }
    setTimeout(() => {
      this.btn[name] = false;
      this.emit({ t: 'evt', src: 'btn', name, down: false, n: this.btnN[name] });
    }, 220);
  }

  private applyVacStage() {
    const val = this.vacCfg.stages[this.vac.stage - 1];
    this.motsig.mode = this.vacCfg.out === 'pwm' ? 'pwm' : this.vacCfg.out;
    if (this.vacCfg.out === 'pwm') this.motsig.duty = Number(val);
    if (this.vacCfg.out === 'servo') this.motsig.us = Number(val);
    if (this.vacCfg.out === 'xiaomi') this.motsig.level = val as XiaomiLevel;
    this.sw.mot = true;
    if (this.vacCfg.brush) this.sw.brush = true;
  }

  private allOff() {
    this.sw.mot = false;
    this.sw.brush = false;
    this.brushPwm = null;
    this.motsig.mode = 'off';
    this.motsig.duty = 0;
    this.vac = { on: false, run: false, stage: 0 };
  }

  // ---------- requests ----------

  async recv(line: string) {
    let req: Request;
    try {
      req = JSON.parse(line);
    } catch {
      return;
    }
    const res = await this.handle(req);
    this.emit({ id: req.id, ...res });
    // Like the backend: board commands go to the shared log, without the client's id.
    if (!req.cmd.startsWith('bk.') && req.cmd !== 'hb') {
      const { id: _id, ...bare } = req;
      this.emit({ t: 'cmdlog', src: 'ui', req: bare, res, ts: Date.now() / 1000 });
    }
  }

  /** First message on a new connection, like the backend's WebSocket. */
  snapshot() {
    this.emit({ t: 'snapshot', status: this.bkStatus(), tel: this.link === 'none' ? null : this.tel(), devices: this.link === 'none' ? [] : this.wireList(), dev: {}, events: [] });
  }

  private needLink(): Res | null {
    return this.link === 'none' ? { ok: false, err: 'keine Platine verbunden' } : null;
  }

  private async handle(q: Request): Promise<Res> {
    const a = q as Record<string, unknown>;
    if (q.cmd.startsWith('bk.')) return this.handleBk(q.cmd, a);
    const nl = this.needLink();
    if (nl) return nl;
    await sleep(15 + Math.random() * 30);
    switch (q.cmd) {
      case 'hello':
        return { ok: true, data: { fw: '0.3.1-mock', board: 'Main PCB V2', mac: 'F4:12:FA:3C:A1:B2', flash_mb: 16, psram_mb: 8, chip_rev: 2, reset: 'POWERON', uptime_ms: Date.now() - this.t0, name: 'OSH-V2-A1B2' } };
      case 'state':
        return { ok: true, data: { tel: this.tel(), devices: this.wireList(), cfg: { vac: this.vacCfg, ntc: this.ntc, cells: this.cells } } };
      case 'reset':
        this.allOff();
        this.emit({ t: 'log', lvl: 'w', msg: 'reset requested' });
        return { ok: true };
      case 'sleep':
        this.allOff();
        this.emit({ t: 'log', lvl: 'i', msg: 'deep sleep (mock: sofort wach)' });
        return { ok: true };
      case 'estop':
        this.allOff();
        this.emit({ t: 'evt', src: 'safety', name: 'estop' });
        return { ok: true };
      case 'sw': return this.cmdSw(a);
      case 'brush.pwm':
        {
        const hz = Number(a.hz ?? 20);
        if (!a.off && (hz < 5 || hz > 200)) return { ok: false, err: 'hz 5–200' };
        this.brushPwm = a.off ? null : { hz, duty: Number(a.duty ?? 0) };
        return { ok: true };
      }
      case 'safety':
        if (a.name === 'ocp' || a.name === 'link') this.safety[a.name] = a.on !== undefined ? Boolean(a.on) : this.safety[a.name];
        if (typeof a.ocp_a === 'number') this.safety.ocp_a = a.ocp_a;
        return { ok: true, data: this.safety };
      case 'ina.cfg': return { ok: true };
      case 'ina.alerttest':
        await sleep(700);
        return { ok: true, data: { pass: true, low_seen: true, released: true } };
      case 'hb':
        return { ok: true };
      case 'ina.reset':
        this.acc = { ah: 0, wh: 0, vmin: Infinity, vmax: -Infinity, imax: 0 };
        return { ok: true };
      case 'ina.regs':
        return { ok: true, data: { '0x00': '0x0010', '0x01': '0xFB68', '0x02': '0x0000', '0x04': '0x0F24', '0x05': '0x1A40', '0x06': '0x0D80', '0x07': '0x0010', '0x0B': '0x0001', '0x3E': '0x5449', '0x3F': '0x2371' } };
      case 'bat.cfg':
        this.cells = Number(a.cells) || this.cells;
        return { ok: true };
      case 'ntc.cfg':
        this.ntc = { b: Number(a.b ?? this.ntc.b), r25: Number(a.r25 ?? this.ntc.r25) };
        return { ok: true };
      case 'ws':
        if (typeof a.n === 'number') this.ws.n = a.n;
        if (typeof a.bright === 'number') this.ws.bright = a.bright;
        return { ok: true, warn: this.sw['5vext'] ? undefined : ['5V_EXT ist aus'] };
      case 'motsig.mode':
        this.motsig.mode = a.mode as MotMode;
        return { ok: true, warn: this.sw.mot ? undefined : ['MOT aus: kein Pegel an J61'] };
      case 'motsig.pwm':
        if (a.freq !== undefined) this.motsig.freq = Number(a.freq);
        if (a.duty !== undefined) this.motsig.duty = Number(a.duty);
        return { ok: true };
      case 'motsig.servo':
        if (a.us !== undefined) this.motsig.us = Number(a.us);
        if (a.hz !== undefined) this.motsig.hz = Number(a.hz);
        return { ok: true };
      case 'motsig.uart':
        if (a.baud !== undefined) this.motsig.baud = Number(a.baud);
        if (a.fmt !== undefined) this.motsig.fmt = String(a.fmt);
        return { ok: true };
      case 'motsig.tx': {
        const hex = a.hex ? String(a.hex) : Array.from(String(a.txt ?? '')).map((c) => c.charCodeAt(0).toString(16).padStart(2, '0')).join('').toUpperCase();
        this.motsig.tx++;
        this.emit({ t: 'evt', src: 'uart', dir: 'tx', hex });
        return { ok: true };
      }
      case 'motsig.xiaomi':
        this.motsig.level = a.level as XiaomiLevel;
        return { ok: true };
      case 'motsig.levels':
        return { ok: true, data: { rx_gpio: 0, tacho_gpio: 0, rx_pin_low: false, tacho_pin_low: false, tacho_edges: 0 } };
      case 'motsig.testsig':
        this.motsig.mode = 'pwm';
        return { ok: true };
      case 'tacho.cfg':
        this.ppr = Number(a.ppr) || this.ppr;
        return { ok: true };
      case 'i2c.scan': return this.cmdScan();
      case 'i2c.speed':
        this.i2cHz = Number(a.hz) || this.i2cHz;
        return { ok: true };
      case 'i2c.recover': return { ok: true, data: { sda: 1, scl: 1 } };
      case 'dev.types':
        // Firmware shape: {types: [{type, name, group, addrs}]}, group as German label.
        return { ok: true, data: { types: DEV_TYPES.map((t) => ({ type: t.type, name: t.name, group: GROUPS.find((g) => g.key === t.group)?.label ?? t.group, addrs: t.addrs })) } };
      case 'dev.list': return { ok: true, data: { devices: this.wireList() } };
      case 'dev.set': return this.cmdDevSet(a);
      case 'dev.cmd': {
        const d = this.devs.find((x) => x.id === a.dev);
        if (!d) return { ok: false, err: 'unknown device id' };
        const { id: _i, cmd: _c, dev: _d, action, ...args } = a;
        return devAction(d, String(action), args);
      }
      case 'dev.test': {
        const d = this.devs.find((x) => x.id === a.dev);
        if (!d) return { ok: false, err: 'unknown device id' };
        await sleep(500);
        const st = this.devState(d);
        return { ok: true, data: { pass: st === 'ok', msg: st === 'ok' ? 'antwortet' : `Status ${st}` } };
      }
      case 'vac.cfg':
        this.vacCfg = { ...this.vacCfg, ...(a as Partial<VacCfg>) };
        delete (this.vacCfg as unknown as Record<string, unknown>).cmd;
        delete (this.vacCfg as unknown as Record<string, unknown>).id;
        return { ok: true, data: this.vacCfg };
      case 'vac':
        if (a.on) {
          this.vac = { on: true, run: false, stage: 0 };
          setTimeout(() => {
            if (!this.vac.on) return;
            this.pressBtn('trig');
            this.vac.run = true;
            this.vac.stage = 1;
            this.stageTimer = 0;
            this.applyVacStage();
            this.emit({ t: 'evt', src: 'vac', name: 'run', stage: 1 });
          }, 1500);
        } else {
          this.allOff();
        }
        return { ok: true };
      case 'exp.loop':
        await sleep(400);
        return { ok: true, data: { spi: true, uart0: true, gpio: false } };
    }
    return { ok: false, err: `unknown cmd ${q.cmd}` };
  }

  private cmdSw(a: Record<string, unknown>): Res {
    const name = String(a.name);
    const warn: string[] = [];
    if (name === 'stat') {
      this.stat = (a.mode as StatMode) ?? (a.on ? 'on' : 'off');
      return { ok: true };
    }
    if (!(name in this.sw)) return { ok: false, err: `unknown switch ${name}` };
    const on = Boolean(a.on);
    if (name === 'mot' && !on && this.rpm > 100) warn.push(`MOT aus bei ${Math.round(this.rpm)} rpm`);
    if (name === '3v3ext' && !on && this.devs.length) warn.push('I2C ohne 3V3_EXT');
    this.sw[name as keyof Sim['sw']] = on;
    if (name === 'mot' && on && this.motsig.mode === 'off') warn.push('Motorsignal aus');
    return { ok: true, warn: warn.length ? warn : undefined };
  }

  private cmdScan(): Res {
    const warn: string[] = [];
    if (!this.sw['3v3ext']) {
      this.sw['3v3ext'] = true;
      warn.push('3V3_EXT eingeschaltet');
    }
    const root = [INA_ADDR];
    const chans: Record<string, number[]> = { 0: [], 1: [], 2: [], 3: [] };
    for (const k of Object.keys(PRESENT)) {
      const [m, addr] = k.split(':');
      if (m === 'r') root.push(Number(addr));
      else chans[m].push(Number(addr));
    }
    // Firmware lists per channel only what is not already visible on the main bus.
    for (const k of Object.keys(chans)) chans[k] = chans[k].filter((x) => !root.includes(x));
    root.sort((x, y) => x - y);
    // Firmware: `mux` only when a PCA9546 is selected or found on 0x70–0x77, with its address under `addr`.
    const muxAddr = this.devs.find((d) => d.type === 'pca9546')?.addr ?? root.find((x) => x >= 0x70 && x <= 0x77);
    const data: Record<string, unknown> = { root, bus: { sda: 1, scl: 1 } };
    if (muxAddr !== undefined) data.mux = { addr: muxAddr, ...chans };
    return { ok: true, data, warn: warn.length ? warn : undefined };
  }

  private cmdDevSet(a: Record<string, unknown>): Res {
    const raw = (a.devices as (Omit<DevEntry, 'mux'> & { mux?: number | null })[]) ?? [];
    const list: DevEntry[] = raw.map((d) => ({ ...d, mux: d.mux === undefined || d.mux === null || d.mux < 0 ? null : d.mux }));
    // Same checks and error texts as the firmware.
    const hasMux = list.some((d) => d.type === 'pca9546');
    for (const d of list) {
      if (d.mux !== null && !hasMux) return { ok: false, err: `${d.id}: mux channel without PCA9546` };
      if (d.addr === INA_ADDR) return { ok: false, err: `${d.id}: 0x45 is the onboard INA237` };
    }
    const conf = conflictMap(list);
    const ids = Object.keys(conf);
    if (ids.length) return { ok: false, err: `0x${list.find((d) => d.id === ids[0])!.addr.toString(16).toUpperCase()}: ${ids.join(' and ')}` };
    const old = new Map(this.devs.map((d) => [d.id, d]));
    this.devs = list.map((d) => ({ ...d, mem: old.get(d.id)?.mem ?? {} }));
    return { ok: true, data: { devices: this.wireList() } };
  }

  /** dev.list entries as the firmware sends them: root bus is mux -1. */
  private wireList() {
    return this.devs.map((d) => ({ id: d.id, type: d.type, addr: d.addr, mux: d.mux ?? -1, name: d.name, st: this.devState(d) }));
  }

  // ---------- backend ----------

  private async handleBk(cmd: string, a: Record<string, unknown>): Promise<Res> {
    switch (cmd) {
      case 'bk.status':
        return { ok: true, data: this.bkStatus() };
      case 'bk.abort': {
        const was = this.busy;
        this.aborted = true;
        for (const [run, f] of this.answers) {
          this.answers.delete(run);
          f(false);
        }
        this.waitBtn = null;
        return { ok: true, data: { aborted: was } };
      }
      case 'bk.ble_scan': {
        await sleep(1400);
        const list: BleDevice[] = [
          { name: 'OSH-V2-A1B2', addr: 'F4:12:FA:3C:A1:B2', rssi: -54 },
          { name: 'OSH-V2-7F30', addr: 'F4:12:FA:3C:7F:30', rssi: -71 },
          { name: 'OSH-V2-0C9E', addr: 'F4:12:FA:3C:0C:9E', rssi: -88 },
        ];
        return { ok: true, data: list };
      }
      case 'bk.connect': {
        await sleep(a.via === 'ble' ? 1200 : 500);
        this.link = a.via === 'ble' ? 'ble' : 'usb';
        this.bleName = this.link === 'ble' ? 'OSH-V2-' + String(a.addr ?? 'A1:B2').slice(-5).replace(':', '') : null;
        this.emit({ t: 'bk', ...this.bkStatus() });
        this.emit({ t: 'log', lvl: 'i', msg: `osh-v2-test-firmware 0.3.1 · reset POWERON` });
        return { ok: true, data: this.bkStatus() };
      }
      case 'bk.disconnect':
        this.link = 'none';
        this.allOff();
        this.emit({ t: 'bk', ...this.bkStatus() });
        return { ok: true };
      case 'bk.tests':
        return { ok: true, data: [...TESTS.map(({ name, label, needs }) => ({ name, label, needs })), ...this.devs.map((d) => ({ name: `dev:${d.id}`, label: d.name, needs: 'any' }))] };
      case 'bk.test': {
        if (this.needLink()) return this.needLink()!;
        if (this.busy) return { ok: false, err: 'es läuft bereits ein Test' };
        const name = String(a.name);
        const run = this.newRun();
        this.busy = true;
        this.aborted = false;
        // Like the backend: an aborted single test sends no "done".
        void this.runTest(run, name)
          .then((steps) => this.emit({ t: 'test', run, name, st: 'done', pass: steps.every((x) => x.st !== 'fail'), steps }))
          .catch(() => undefined)
          .finally(() => (this.busy = false));
        return { ok: true, data: { run } };
      }
      case 'bk.check': {
        if (this.needLink()) return this.needLink()!;
        if (this.busy) return { ok: false, err: 'es läuft bereits ein Test' };
        const run = this.newRun();
        this.busy = true;
        this.aborted = false;
        void this.runCheck(run).finally(() => (this.busy = false));
        return { ok: true, data: { run } };
      }
      case 'bk.answer': {
        const f = this.answers.get(Number(a.run));
        if (!f) return { ok: false, err: 'keine offene Frage' };
        this.answers.delete(Number(a.run));
        this.waitBtn = null;
        f(Boolean(a.ok));
        return { ok: true };
      }
      case 'bk.report':
        return { ok: true, data: { markdown: this.lastReport } };
      case 'bk.steps': {
        if (this.needLink()) return this.needLink()!;
        if (this.busy) return { ok: false, err: 'es läuft bereits ein Test' };
        const run = this.newRun();
        this.busy = true;
        this.aborted = false;
        void this.runSteps(String(a.out ?? 'pwm') as VacCfg['out']).finally(() => (this.busy = false));
        return { ok: true, data: { run } };
      }
    }
    return { ok: false, err: `unknown cmd ${cmd}` };
  }

  private bkStatus() {
    return {
      link: this.link,
      want: this.link === 'none' ? null : this.link,
      error: '',
      clients: 1,
      name: this.link === 'none' ? null : this.bleName ?? 'OSH-V2-A1B2',
      port: this.link === 'usb' ? '/dev/cu.usbmodem1101' : null,
      ble_name: this.bleName,
      rssi: this.link === 'ble' ? this.rssi : null,
    };
  }

  private newRun() {
    return ++this.runN;
  }

  private ask(run: number, name: string, step: string, question: string, wait?: 'btn'): Promise<boolean> {
    this.emit({ t: 'test', run, name, step, st: 'ask', msg: '', ask: question, wait: wait ?? null });
    if (wait === 'btn') {
      const btn = step.toLowerCase();
      this.waitBtn = { run, btn };
      // Simulated operator presses the button after a moment.
      setTimeout(() => this.waitBtn?.run === run && this.waitBtn.btn === btn && this.pressBtn(btn as keyof Sim['btn']), 1800);
    }
    return new Promise((res) => this.answers.set(run, res));
  }

  /** Runs the steps of one test under run `run`; messages carry the test name (also inside a check). Throws when aborted. */
  private async runTest(run: number, name: string) {
    const msgName = name;
    let steps = TESTS.find((t) => t.name === name)?.steps;
    if (!steps && name.startsWith('dev:')) {
      const d = this.devs.find((x) => `dev:${x.id}` === name);
      const visual = d && ['ssd1306_64', 'ssd1306_32', 'sh1107', 'is31fl3741'].includes(d.type);
      steps = [{ step: 'antwortet' }, visual ? { step: 'Testbild', ask: `${d?.name}: Testbild sichtbar?` } : { step: 'Funktion', ms: 1500 }];
    }
    steps ??= [{ step: name }];
    const out: { test: string; step: string; st: 'pass' | 'fail' | 'skip'; msg: string }[] = [];
    for (const s of steps) {
      if (this.aborted) throw new Error('abgebrochen');
      this.emit({ t: 'test', run, name: msgName, step: s.step, st: 'run', msg: '' });
      await sleep(s.ms ?? 400 + Math.random() * 400);
      if (this.aborted) throw new Error('abgebrochen');
      let st: 'pass' | 'fail' | 'skip';
      if (s.ask) {
        const ok = await this.ask(run, msgName, s.step, s.ask, s.wait);
        if (this.aborted) throw new Error('abgebrochen');
        st = ok ? 'pass' : s.wait ? 'skip' : 'fail';
      } else if (name.startsWith('dev:')) st = this.devState(this.devs.find((x) => `dev:${x.id}` === name)!) === 'ok' ? 'pass' : 'fail';
      else st = Math.random() >= (s.failRate ?? 0.04) ? 'pass' : 'fail';
      const msg = st === 'fail' ? 'Mock: Abweichung' : st === 'skip' ? 'übersprungen' : '';
      this.emit({ t: 'test', run, name: msgName, step: s.step, st, msg });
      out.push({ test: msgName, step: s.step, st, msg });
    }
    return out;
  }

  private async runCheck(run: number) {
    const names = [...TESTS.map((t) => t.name), ...this.devs.map((d) => `dev:${d.id}`)];
    const all: Awaited<ReturnType<Sim['runTest']>> = [];
    // Like the backend: every sub-test ends with its own "done", the run with a final "done" named "check".
    try {
      for (const nm of names) {
        const steps = await this.runTest(run, nm);
        all.push(...steps);
        this.emit({ t: 'test', run, name: nm, st: 'done', pass: steps.every((x) => x.st !== 'fail'), steps });
      }
    } catch {
      all.push({ test: 'check', step: 'Abbruch', st: 'skip', msg: 'abgebrochen' });
    }
    const pass = all.every((x) => x.st !== 'fail') && !this.aborted;
    const perTest = names.map((nm) => {
      const st = all.filter((x) => x.test === nm);
      return [nm, st.some((x) => x.st === 'fail') ? 'FAIL' : st.every((x) => x.st === 'skip') ? 'SKIP' : 'PASS'] as const;
    });
    this.lastReport = [
      `# Platinen-Check OSH-V2-A1B2`,
      '',
      `- Datum: ${new Date().toLocaleString('de-DE')}`,
      `- Firmware: 0.3.1-mock`,
      `- MAC: F4:12:FA:3C:A1:B2`,
      `- Ergebnis: **${pass ? 'PASS' : 'FAIL'}**`,
      '',
      '| Test | Ergebnis |',
      '|---|---|',
      ...perTest.map(([nm, r]) => `| ${nm} | ${r} |`),
      '',
      '## Schritte',
      '',
      ...all.map((x) => `- ${x.test} · ${x.step}: ${x.st.toUpperCase()}${x.msg ? ` (${x.msg})` : ''}`),
      '',
    ].join('\n');
    if (this.aborted) this.allOff();
    this.emit({ t: 'test', run, name: 'check', st: 'done', pass, steps: all });
  }

  /** Like the backend: fixed stages per output type, a "run" message per row, then "done". */
  private async runSteps(out: VacCfg['out']) {
    const stages: (number | string)[] = out === 'pwm' ? [20, 40, 60, 80, 100] : out === 'servo' ? [1100, 1300, 1500, 1700, 1900] : ['eco', 'mid', 'boost'];
    const rows: StepRow[] = [];
    this.motsig.mode = out;
    this.sw.mot = true;
    for (const st of stages) {
      if (this.aborted) break;
      if (out === 'pwm') this.motsig.duty = Number(st);
      if (out === 'servo') this.motsig.us = Number(st);
      if (out === 'xiaomi') this.motsig.level = st as XiaomiLevel;
      await sleep(1600);
      const t = this.tel();
      rows.push({ set: out === 'pwm' ? `${st} %` : out === 'servo' ? `${st} µs` : String(st), v: t.bat.v, i: t.bat.i, p: t.bat.p, rpm: t.tacho.rpm });
      this.emit({ t: 'steps', st: 'run', rows: [...rows] });
    }
    this.allOff();
    this.emit({ t: 'steps', st: 'done', rows: [...rows] });
  }
}

export function mockTransport(): TransportFactory {
  return (h) => {
    const sim = new Sim((obj) => h.onLine(JSON.stringify(obj)));
    const open = setTimeout(() => {
      h.onOpen();
      sim.snapshot();
    }, 80);
    return {
      send: (line) => void sim.recv(line),
      close: () => {
        clearTimeout(open);
        sim.stop();
      },
    };
  };
}

