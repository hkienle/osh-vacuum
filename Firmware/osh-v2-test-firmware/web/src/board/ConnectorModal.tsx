// Pinout modal: large top view of a connector, pin table with live values, board crop for orientation.
import { useEffect, useRef, useState, type ReactNode } from 'react';
import { useStore } from '../store';
import { attach } from '../attach';
import { nav } from '../nav';
import { num } from '../lib/fmt';
import { compCandidates } from '../lib/tests';
import { TestButton } from '../ui/TestButton';
import { brief } from '../ui/Briefing';
import { IconClose } from '../ui/icons';
import type { Tel } from '../proto';
import { CONNECTORS, type Conn, type LiveKey, type Pin } from './pinout';
import { PART_INFO } from './model';
import { partByRef } from './Board';
import { RENDER } from './geometry';
import boardImg from './board-top.webp';
import { PART_DESC, tip } from '../lib/tips';

type LiveLvl = 'on' | 'off' | 'bad';
interface LiveVal { text: string; lvl: LiveLvl }

export function ConnectorModal() {
  const ref = nav.use((v) => v.pin);
  const conn = ref ? CONNECTORS[ref] : undefined;
  const close = () => nav.set({ pin: '' });
  const box = useRef<HTMLDivElement>(null);

  useEffect(() => {
    if (!conn) return;
    const prev = document.activeElement as HTMLElement | null;
    box.current?.querySelector<HTMLElement>('.modal-x')?.focus();
    const onKey = (e: KeyboardEvent) => {
      if (brief.get().name) return; // the briefing on top handles its own keys
      if (e.key === 'Escape') { e.stopPropagation(); close(); }
      if (e.key === 'Tab' && box.current) {
        const f = [...box.current.querySelectorAll<HTMLElement>('button:not(:disabled), [tabindex="0"]')];
        if (!f.length) return;
        const i = f.indexOf(document.activeElement as HTMLElement);
        if (e.shiftKey && i <= 0) { e.preventDefault(); f[f.length - 1].focus(); }
        else if (!e.shiftKey && i === f.length - 1) { e.preventDefault(); f[0].focus(); }
      }
    };
    window.addEventListener('keydown', onKey, true);
    return () => {
      window.removeEventListener('keydown', onKey, true);
      prev?.focus?.();
    };
  }, [conn]);

  if (!conn) return null;
  return (
    <div className="modal-bg" onMouseDown={(e) => e.target === e.currentTarget && close()}>
      <div className="modal" role="dialog" aria-modal="true" aria-label={`${conn.ref} ${conn.name} Pinbelegung`} ref={box}>
        <ModalBody conn={conn} onClose={close} />
      </div>
    </div>
  );
}

function ModalBody({ conn, onClose }: { conn: Conn; onClose(): void }) {
  const tel = useStore((s) => s.tel);
  const link = useStore((s) => s.bk.link);
  const jp60 = attach.use((a) => a.jp60);
  const [hot, setHot] = useState<string | null>(null);
  const comp = PART_INFO[conn.ref]?.comp;
  const live = (k?: LiveKey) => (k ? liveVal(k, tel, jp60, link) : null);
  return (
    <>
      <header className="modal-h">
        <span className="reftag big">{conn.ref}</span>
        <h2>{conn.name}</h2>
        <span className="modal-sub" data-tip={tip(conn.part, PART_DESC[conn.ref])}>{conn.part}</span>
        <span className="grow" />
        <button className="icon-btn modal-x" data-tip="Schließen (Esc)" onClick={onClose}><IconClose /></button>
      </header>
      <div className="modal-top">
        <div className="conn-draw">
          <ConnDrawing conn={conn} hot={hot} setHot={setHot} jp60={jp60} />
          <div className="conn-legend">
            <span className="pk-gnd" data-tip="Masse (GND)"><i />Masse</span><span className="pk-pwr" data-tip={'Versorgung\nSpannungsführender Pin (Akku, 5 V, 3,3 V)'}><i />Versorgung</span><span className="pk-sig" data-tip={'Signal\nDaten- oder Steuerleitung zum ESP32-S3'}><i />Signal</span>
            <span className="faint" data-tip={'Pin 1\nDreieck markiert Pin 1 wie im Siebdruck\nAnsicht von oben auf die Platine'}>▼ Pin 1 wie Siebdruck</span>
          </div>
        </div>
        <BoardCrop refName={conn.ref} />
      </div>
      <table className={`ptbl ${conn.pins.length > 6 ? "dense" : ""}`}>
        <thead><tr><th>Pin</th><th>Netz</th><th>Funktion</th><th>Richtung · Pegel</th><th className="r" data-tip={'Live\nAktueller Zustand aus der Telemetrie'}>Live</th></tr></thead>
        <tbody>
          {conn.pins.map((p) => {
            const lv = live(p.live);
            return (
              <tr key={p.n} className={hot === p.n ? 'hot' : ''} onMouseEnter={() => setHot(p.n)} onMouseLeave={() => setHot(null)}>
                <td><span className={`pnum pk-${p.kind}`}>{p.n}</span></td>
                <td className={`mono pk-${p.kind}`}>{p.net}</td>
                <td>{p.fn}</td>
                <td className="muted">{p.dir}</td>
                <td className="r">{lv ? <span className={`lv lv-${lv.lvl}`}>{lv.text}</span> : <span className="faint">–</span>}</td>
              </tr>
            );
          })}
        </tbody>
      </table>
      <footer className="modal-f">
        {comp && <TestButton candidates={compCandidates(comp)} from={conn.ref} />}
        <span className="grow" />
        {comp && <button className="btn" data-tip={'Bedienung im Inspektor\nSchließt die Pinbelegung, Messwerte und Bedienung bleiben rechts'} onClick={() => { nav.set({ view: 'board' }); onClose(); }}>Bedienung im Inspektor</button>}
        <button className="btn btn-primary" data-tip="Schließen (Esc)" onClick={onClose}>Fertig</button>
      </footer>
    </>
  );
}

// ---------- live values ----------

function liveVal(k: LiveKey, tel: Tel | null, jp60: 'none' | '3v3' | '5v', link: string): LiveVal | null {
  if (!tel) return null;
  const { sw, bat, motsig: m, tacho, temp, ws, i2c, btn } = tel;
  const onoff = (on: boolean, t = on ? 'an' : 'aus'): LiveVal => ({ text: t, lvl: on ? 'on' : 'off' });
  switch (k) {
    case 'vbat': return bat.src === 'bat' ? { text: `${num(bat.v, 2)} V`, lvl: 'on' } : { text: 'kein Akku', lvl: 'off' };
    case 'motsw': return onoff(sw.mot, sw.mot ? `an · ${num(bat.i, 2)} A` : 'aus');
    case 'brushsw': return onoff(sw.brush || !!tel.brush_pwm, tel.brush_pwm ? `PWM ${tel.brush_pwm.duty} %` : sw.brush ? 'an' : 'aus');
    case '3v3ext': return onoff(sw['3v3ext']);
    case '5vext': return onoff(sw['5vext']);
    case 'vmot_in': return jp60 === 'none' ? { text: 'offen', lvl: 'bad' } : onoff(jp60 === '3v3' ? sw['3v3ext'] : sw['5vext'], jp60 === '3v3' ? '3,3 V' : '5 V');
    case 'vmot': {
      if (jp60 === 'none') return { text: 'keine Kappe', lvl: 'bad' };
      const rail = jp60 === '3v3' ? sw['3v3ext'] : sw['5vext'];
      return onoff(sw.mot && rail, sw.mot && rail ? (jp60 === '3v3' ? '3,3 V' : '5 V') : !sw.mot ? 'aus (MOT)' : 'aus (Schiene)');
    }
    case 'tx': return onoff(m.mode !== 'off', m.mode === 'off' ? 'aus' : m.mode === 'pwm' ? `PWM ${m.duty} % · ${m.freq} Hz` : m.mode === 'servo' ? `${m.us} µs` : `${m.mode} · TX ${m.tx}`);
    case 'rx': return { text: `${m.rx} Frames${m.err ? ` · ${m.err} Fehler` : ''}`, lvl: m.err ? 'bad' : m.rx ? 'on' : 'off' };
    case 'tacho': return onoff(tacho.rpm > 0, `${num(tacho.rpm, 0)} rpm · ${num(tacho.hz, 0)} Hz`);
    case 'ntc': return temp.ntc_st === 'ok' ? { text: `${num(temp.ntc, 1)} °C · ${num((temp.ntc_r ?? 0) / 1000, 2)} kΩ`, lvl: 'on' } : { text: temp.ntc_st === 'off' ? '3V3_EXT aus' : temp.ntc_st === 'open' ? 'offen' : 'Kurzschluss', lvl: temp.ntc_st === 'off' ? 'off' : 'bad' };
    case 'din': return onoff(sw['5vext'] && ws.n > 0, `${ws.n} LEDs · ${ws.bright} %`);
    case 'sda':
    case 'scl': return sw['3v3ext'] ? { text: `${i2c.hz / 1000} kHz${i2c.err ? ` · ${i2c.err} Fehler` : ''}`, lvl: i2c.err ? 'bad' : 'on' } : { text: 'ohne Pull-up', lvl: 'off' };
    case 'btn:trig': return onoff(btn.trig, btn.trig ? 'gedrückt' : 'offen');
    case 'btn:plus': return onoff(btn.plus, btn.plus ? 'gedrückt' : 'offen');
    case 'btn:minus': return onoff(btn.minus, btn.minus ? 'gedrückt' : 'offen');
    case 'usb': return onoff(link === 'usb' || !!tel.usb, link === 'usb' ? 'verbunden' : tel.usb ? '5 V' : '–');
  }
}

// ---------- drawings ----------

interface PinPos { pin: Pin; x: number; y: number; sq?: boolean; r?: number; label?: 'below' | 'above' | 'none'; ly?: number }

function ConnDrawing({ conn, hot, setHot, jp60 }: { conn: Conn; hot: string | null; setHot(n: string | null): void; jp60: string }) {
  const { w, h, body, pins, extra } = layout(conn, jp60);
  return (
    <svg className="conn-svg" viewBox={`0 0 ${w} ${h}`} style={{ maxHeight: 220 }}>
      {body}
      {pins.map((p, i) => {
        const r = p.r ?? 8;
        const on = hot === p.pin.n;
        return (
          <g key={p.pin.n} className={`cpin pk-${p.pin.kind} ${on ? 'hot' : ''}`} data-tip={tip(`Pin ${p.pin.n} · ${p.pin.net}`, p.pin.fn, p.pin.dir !== '–' && p.pin.dir)} onMouseEnter={() => setHot(p.pin.n)} onMouseLeave={() => setHot(null)}>
            {p.sq ? <rect x={p.x - r} y={p.y - r} width={2 * r} height={2 * r} rx={2} className="cpin-pad" /> : <circle cx={p.x} cy={p.y} r={r} className="cpin-pad" />}
            <circle cx={p.x} cy={p.y} r={r * 0.42} className="cpin-core" />
            {p.label !== 'none' && (
              <>
                <text x={p.x} y={p.ly ?? (p.label === 'above' ? p.y - r - 8 : p.y + r + 17)} textAnchor="middle" className="cpin-n">{p.pin.n}</text>
                <text x={p.x} y={(p.ly ?? (p.label === 'above' ? p.y - r - 8 : p.y + r + 17)) + (p.label === 'above' ? -16 : 16)} textAnchor="middle" className="cpin-net">{short(p.pin.net)}</text>
              </>
            )}
            {p.label === 'none' && <text x={p.x} y={p.y + 4} textAnchor="middle" className="cpin-in">{p.pin.n}</text>}
            {i === 0 && conn.type !== 'usbc' && (conn.type === 'hdr2x7' ? <path d={`M${p.x - r - 16} ${p.y - 7} v14 l9 -7 z`} className="pin1" /> : <path d={`M${p.x - 7} ${p.y - r - 14} h14 l-7 9 z`} className="pin1" />)}
          </g>
        );
      })}
      {extra}
    </svg>
  );
}

const short = (net: string) => net.replace('MOT_TX_PWM', 'TX/PWM').replace('WS2812_DIN', 'DIN').replace(/^(I2C_|BTN_|SPI_|EXP_)/, '');

function layout(conn: Conn, jp60: string): { w: number; h: number; body: ReactNode; pins: PinPos[]; extra?: ReactNode } {
  const n = conn.pins.length;
  switch (conn.type) {
    case 'ph':
    case 'sh': {
      const pitch = conn.type === 'ph' ? 64 : 52;
      const bw = n * pitch + 40;
      const w = Math.max(bw + 40, 260);
      const x0 = (w - bw) / 2;
      const dark = conn.type === 'sh';
      return {
        w, h: 170,
        body: <>
          <rect x={x0} y={34} width={bw} height={76} rx={6} className={dark ? 'c-sh' : 'c-ph'} />
          <rect x={x0 + 12} y={50} width={bw - 24} height={42} rx={4} className={dark ? 'c-sh-cav' : 'c-ph-cav'} />
          <rect x={x0 + 30} y={100} width={bw - 60} height={6} rx={2} className={dark ? 'c-sh-cav' : 'c-ph-tab'} />
        </>,
        pins: conn.pins.map((pin, i) => ({ pin, x: x0 + 20 + pitch * (i + 0.5), y: 71, sq: true, r: conn.type === 'ph' ? 9 : 7, label: 'below' as const, ly: 134 })),
      };
    }
    case 'xt60': {
      const w = 340;
      const d = 'M40 30 H270 L300 60 V140 L270 170 H40 Z';
      return {
        w, h: 230,
        body: <path d={d} className="c-xt60" />,
        pins: conn.pins.map((pin, i) => ({ pin, x: 110 + i * 110, y: 100, r: 30, label: 'none' as const })),
        extra: conn.pins.map((pin, i) => (
          <g key={pin.n}>
            <text x={110 + i * 110} y={200} textAnchor="middle" className={`cpin-net pk-${pin.kind}`}>{pin.n} · {short(pin.net)}</text>
            <text x={110 + i * 110} y={64} textAnchor="middle" className="c-xt-sign">{pin.kind === 'gnd' ? '−' : '+'}</text>
          </g>
        )),
      };
    }
    case 'term':
      return {
        w: 300, h: 200,
        body: <><rect x={60} y={30} width={180} height={110} rx={6} className="c-term" /><rect x={60} y={30} width={180} height={26} rx={6} className="c-term-mouth" /></>,
        pins: conn.pins.map((pin, i) => ({ pin, x: 110 + i * 80, y: 92, r: 22, label: 'below' as const, ly: 166 })),
        extra: conn.pins.map((pin, i) => <line key={pin.n} x1={98 + i * 80} y1={92} x2={122 + i * 80} y2={92} className="c-slot" />),
      };
    case 'hdr2x7': {
      const pitch = 52;
      const w = 7 * pitch + 60;
      const byN = (k: number) => conn.pins.find((p) => p.n === String(k))!;
      const pins: PinPos[] = [];
      for (let c = 0; c < 7; c++) {
        pins.push({ pin: byN(2 * c + 1), x: 30 + pitch * (c + 0.5), y: 128, sq: c === 0, r: 11, label: 'below', ly: 170 });
        pins.push({ pin: byN(2 * c + 2), x: 30 + pitch * (c + 0.5), y: 78, r: 11, label: 'above', ly: 46 });
      }
      pins.sort((a, b) => Number(a.pin.n) - Number(b.pin.n));
      return { w, h: 200, body: <rect x={22} y={56} width={w - 44} height={94} rx={4} className="c-hdr" />, pins };
    }
    case 'hdr1x3': {
      const pins = conn.pins.map((pin, i) => ({ pin, x: 90 + i * 70, y: 90, sq: i === 0, r: 12, label: 'below' as const, ly: 146 }));
      const cap = jp60 === '3v3' ? 0 : jp60 === '5v' ? 1 : -1;
      return {
        w: 320, h: 190,
        body: <rect x={50} y={60} width={220} height={60} rx={4} className="c-hdr" />,
        pins,
        extra: cap >= 0 ? <rect x={68 + cap * 70} y={58} width={114} height={64} rx={8} className="c-cap" pointerEvents="none" /> : null,
      };
    }
    case 'usbc':
      return {
        w: 420, h: 200,
        body: <><rect x={50} y={36} width={320} height={96} rx={48} className="c-usb" /><rect x={90} y={66} width={240} height={36} rx={8} className="c-usb-tongue" /></>,
        pins: conn.pins.map((pin, i) => ({ pin, x: 110 + i * 50, y: 84, r: 8, label: 'below' as const, ly: 158 })),
      };
  }
}

// ---------- board crop ----------

function BoardCrop({ refName }: { refName: string }) {
  const p = partByRef(refName);
  if (!p) return null;
  const m = 9;
  const side = Math.max(p.w, p.h) + 2 * m;
  const x = Math.min(Math.max(p.x - side / 2, -2), RENDER.w + 2 - side);
  const y = Math.min(Math.max(p.y - side / 2, -2), RENDER.h + 2 - side);
  return (
    <div className="crop">
      <svg viewBox={`${x} ${y} ${side} ${side}`}>
        <rect x={x} y={y} width={side} height={side} className="crop-bg" />
        <image href={boardImg} x={0} y={0} width={RENDER.w} height={RENDER.h} preserveAspectRatio="none" />
        <rect x={p.x - p.w / 2 - 0.5} y={p.y - p.h / 2 - 0.5} width={p.w + 1} height={p.h + 1} rx={1} className="mark-sel" />
      </svg>
      <span className="crop-l" data-tip={'Lage auf der Platine\nAusschnitt der Oberseite, Stecker markiert'}>Lage auf der Platine</span>
    </div>
  );
}
