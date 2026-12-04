// The Main PCB V2 as KiCad top render with an interactive overlay (mm frame, geometry from KiCad).
import { memo, useRef, useState, type MouseEvent as RME } from 'react';
import { useStore } from '../store';
import { attach } from '../attach';
import { PARTS, RENDER, type Part } from './geometry';
import { PART_INFO, refsOf } from './model';
import { CONNECTORS } from './pinout';
import { compCandidates } from '../lib/tests';
import { num } from '../lib/fmt';
import boardImg from './board-top.webp';
import { PART_DESC, RES_TIP, TP_EXPECT, type ResKey } from '../lib/tips';

const BY_REF: Record<string, Part> = Object.fromEntries(PARTS.map((p) => [p.ref, p]));
export const partByRef = (ref: string): Part | undefined => BY_REF[ref];

const VB = { x: -10, y: -4.4, w: 88, h: 99.6 };

type St = 'off' | 'on' | 'bad' | 'warn';

interface Props {
  sel?: string;
  /** Click on a part: inspector key and the ref that was clicked. '' = background. */
  onSelect?(comp: string, ref?: string): void;
  /** Double click on a part (e.g. open the connector pinout). */
  onOpen?(comp: string, ref: string): void;
  /** Inspector keys currently under test. */
  marks?: string[];
  /** Extra refs to mark (e.g. test points named in an open question). */
  markRefs?: string[];
  /** Static rendering without telemetry (start screen). */
  still?: boolean;
  className?: string;
  /** Visible area in board mm (zoom); default: whole board with badges. */
  view?: { x: number; y: number; w: number; h: number };
  /** Label every marked part with ref and name (also connectors and LEDs, not only test points). */
  tags?: boolean;
  /** Outline of a zoomed area (overview next to a zoomed board). */
  frame?: { x: number; y: number; w: number; h: number };
}

/** Area around the given refs, at least `min` mm wide, with the aspect ratio w/h = `aspect`, kept on the board. */
export function cropFor(refs: string[], aspect = 1, min = 26, margin = 7): Props['view'] {
  const ps = refs.map((r) => BY_REF[r]).filter(Boolean);
  if (!ps.length) return undefined;
  let x0 = Math.min(...ps.map((p) => p.x - p.w / 2)) - margin;
  let x1 = Math.max(...ps.map((p) => p.x + p.w / 2)) + margin;
  let y0 = Math.min(...ps.map((p) => p.y - p.h / 2)) - margin;
  let y1 = Math.max(...ps.map((p) => p.y + p.h / 2)) + margin;
  let w = Math.max(x1 - x0, min);
  let h = Math.max(y1 - y0, min / aspect);
  if (w / h < aspect) w = h * aspect; else h = w / aspect;
  const cx = (x0 + x1) / 2;
  const cy = (y0 + y1) / 2;
  if (w >= VB.w || h >= VB.h) return undefined;
  x0 = Math.min(Math.max(cx - w / 2, -4), RENDER.w + 4 - w);
  y0 = Math.min(Math.max(cy - h / 2, -4), RENDER.h + 4 - h);
  x1 = x0 + w;
  y1 = y0 + h;
  return { x: x0, y: y0, w, h };
}

// ---------- live view model ----------

interface Live {
  st: Record<string, St>;
  val: Record<string, string>;
  pressed: Record<string, boolean>;
  leds: Record<string, boolean>;
  results: Record<string, string | undefined>;
}

function useLive(still: boolean): Live {
  const tel = useStore((s) => s.tel);
  const devs = useStore((s) => s.devList);
  const btnCount = useStore((s) => s.btnCount);
  const lastResult = useStore((s) => s.lastResult);
  const link = useStore((s) => s.bk.link);
  const a = attach.use((v) => v);
  const st: Record<string, St> = {};
  const val: Record<string, string> = {};
  const results: Record<string, string | undefined> = {};
  if (still || !tel) return { st, val, pressed: {}, leds: {}, results };
  const { bat, sw, motsig: m, temp, ws, btn } = tel;

  // battery is measured by the INA237, which needs 3V3_EXT (I2C pull-ups): without it the state is unknown, not "off"
  st.J10 = bat.src === 'bat' ? 'on' : bat.src === 'usb' ? 'off' : 'warn';
  val.J10 = bat.src === 'bat' ? `${num(bat.v, 2)} V` : bat.src === 'usb' ? 'nur USB' : sw['3v3ext'] ? 'INA fehlt' : '? 3V3_EXT aus';
  st.J20 = sw.mot ? 'on' : 'off';
  val.J20 = sw.mot ? `${num(bat.i, 2)} A` : 'aus';
  const brushOn = sw.brush || !!tel.brush_pwm;
  st.J22 = a.brush && brushOn ? 'on' : 'off';
  val.J22 = !a.brush ? 'keine' : tel.brush_pwm ? `PWM ${tel.brush_pwm.duty} %` : sw.brush ? 'an' : 'aus';
  st.J61 = m.err > 0 ? 'warn' : m.mode !== 'off' ? 'on' : 'off';
  val.J61 = m.mode === 'off' ? 'aus' : m.mode === 'pwm' ? `PWM ${m.duty} %` : m.mode === 'servo' ? `${m.us} µs` : m.mode === 'uart' ? `UART` : `Xiaomi`;
  st.J53 = !a.ntc ? 'off' : temp.ntc_st === 'ok' ? 'on' : temp.ntc_st === 'off' ? 'off' : 'bad';
  val.J53 = !a.ntc ? 'keiner' : temp.ntc_st === 'ok' ? `${num(temp.ntc, 1)} °C` : temp.ntc_st === 'open' ? 'offen' : temp.ntc_st === 'short' ? 'Schluss' : 'aus';
  st.J60 = sw['5vext'] && ws.n > 0 ? 'on' : 'off';
  val.J60 = sw['5vext'] ? `${ws.n} LEDs` : 'aus';
  const pressed: Record<string, boolean> = {};
  for (const [r, sr, b] of [['J50', 'SW50', 'trig'], ['J51', 'SW51', 'plus'], ['J52', 'SW52', 'minus']] as const) {
    st[r] = btn[b] ? 'on' : 'off';
    val[r] = btn[b] ? 'gedrückt' : `${btnCount[b]}×`;
    pressed[r] = pressed[sr] = btn[b];
  }
  pressed.SW2 = btn.boot;
  const bad = devs.some((d) => d.st && d.st !== 'ok' && d.st !== 'off' && d.st !== 'init');
  // all four are plain Qwiic ports on one shared bus; the device count lives in the "Geräte" group of the live panel
  for (const r of ['J62', 'J63', 'J64', 'J65']) {
    st[r] = !sw['3v3ext'] ? 'off' : bad ? 'warn' : 'on';
    val[r] = !sw['3v3ext'] ? 'aus' : 'Qwiic';
  }
  st.J40 = 'off';
  val.J40 = 'EXP';
  st.J1 = link === 'usb' ? 'on' : 'off';
  val.J1 = link === 'usb' ? 'USB' : link === 'ble' ? 'BLE' : 'USB';
  if (tel.flt) st.U13 = 'bad';

  for (const [ref, info] of Object.entries(PART_INFO)) {
    if (!info.comp || !info.side) continue;
    for (const c of compCandidates(info.comp)) {
      if (lastResult[c]) {
        results[ref] = lastResult[c];
        break;
      }
    }
  }
  return { st, val, pressed, results, leds: { D2: sw.stat !== 'off', D23: sw.mot, D28: sw.brush } };
}

// ---------- component ----------

export const Board = memo(function Board({ sel, onSelect, onOpen, marks = [], markRefs: extra = [], still = false, className, view, tags = false, frame }: Props) {
  const live = useLive(still);
  const wrap = useRef<HTMLDivElement>(null);
  const [hover, setHover] = useState<{ ref: string; x: number; y: number } | null>(null);
  const selAll = sel ? refsOf(sel) : [];
  // one clear outline per selection: connectors win over helper parts like shunt or INA
  const primary = selAll.filter((r) => PART_INFO[r]?.side);
  const selRefs = new Set(primary.length ? primary : selAll);
  const markRefs = new Set([...marks.flatMap(refsOf), ...extra]);
  const interactive = !!onSelect && !still;

  const enter = (ref: string) => (e: RME) => {
    if (!interactive) return;
    const r = wrap.current!.getBoundingClientRect();
    setHover({ ref, x: e.clientX - r.left, y: e.clientY - r.top });
  };
  const leave = () => setHover(null);
  const click = (ref: string) => (e: RME) => {
    e.stopPropagation();
    const c = PART_INFO[ref]?.comp;
    if (c) onSelect!(c, ref);
  };
  const dbl = (ref: string) => (e: RME) => {
    e.stopPropagation();
    const c = PART_INFO[ref]?.comp;
    if (c && onOpen) onOpen(c, ref);
  };

  const parts = PARTS.filter((p) => PART_INFO[p.ref] || p.kind === 'tp');

  return (
    <div ref={wrap} className={`board ${className ?? ''} ${still ? 'still' : ''}`} onMouseLeave={leave}>
      <svg viewBox={view ? `${view.x} ${view.y} ${view.w} ${view.h}` : `${VB.x} ${VB.y} ${VB.w} ${VB.h}`} preserveAspectRatio="xMidYMid meet" onClick={() => interactive && onSelect!('')}>
        <defs>
          <filter id="b-glow" x="-60%" y="-60%" width="220%" height="220%"><feGaussianBlur stdDeviation="1" /></filter>
          <filter id="b-led" x="-200%" y="-200%" width="500%" height="500%"><feGaussianBlur stdDeviation="1.3" /></filter>
          <filter id="b-shadow" x="-10%" y="-10%" width="120%" height="120%"><feGaussianBlur stdDeviation="1.4" /></filter>
          <clipPath id="b-clip"><rect x={0} y={0} width={RENDER.w} height={RENDER.h} rx={4.6} /></clipPath>
        </defs>

        <rect x={0.4} y={1.2} width={RENDER.w} height={RENDER.h} rx={4.6} className="pcb-shadow" filter="url(#b-shadow)" />
        <image href={boardImg} x={0} y={0} width={RENDER.w} height={RENDER.h} clipPath="url(#b-clip)" preserveAspectRatio="none" />

        {/* state rims */}
        {parts.map((p) => {
          const s = live.st[p.ref];
          if (s !== 'on' && s !== 'bad' && s !== 'warn') return null;
          return (
            <g key={'s' + p.ref} pointerEvents="none" className={`rim rim-${s}`}>
              <rect x={p.x - p.w / 2} y={p.y - p.h / 2} width={p.w} height={p.h} rx={1} className="rim-glow" filter="url(#b-glow)" />
              <rect x={p.x - p.w / 2} y={p.y - p.h / 2} width={p.w} height={p.h} rx={1} className="rim-tint" />
              <rect x={p.x - p.w / 2} y={p.y - p.h / 2} width={p.w} height={p.h} rx={1} className="rim-line" />
            </g>
          );
        })}

        {/* LEDs and buttons */}
        {(['D2', 'D23', 'D28'] as const).filter((r) => live.leds[r]).map((r) => {
          const p = BY_REF[r];
          return (
            <g key={r} pointerEvents="none">
              <circle cx={p.x} cy={p.y} r={3} className="led-glow" filter="url(#b-led)" />
              <rect x={p.x - 1.2} y={p.y - 0.5} width={2.4} height={1} rx={0.3} className="led-core" />
            </g>
          );
        })}
        {(['SW50', 'SW51', 'SW52', 'SW2'] as const).filter((r) => live.pressed[r]).map((r) => {
          const p = BY_REF[r];
          return <circle key={r} cx={p.x} cy={p.y} r={2.4} className="press-glow" filter="url(#b-led)" pointerEvents="none" />;
        })}

        {/* hit areas */}
        {parts.map((p) => {
          const info = PART_INFO[p.ref];
          const clickable = interactive && !!info?.comp;
          const tp = p.kind === 'tp';
          return (
            <rect
              key={'h' + p.ref}
              x={p.x - p.w / 2 - (tp ? 0.4 : 0.3)} y={p.y - p.h / 2 - (tp ? 0.4 : 0.3)} width={p.w + (tp ? 0.8 : 0.6)} height={p.h + (tp ? 0.8 : 0.6)} rx={tp ? 1.2 : 0.9}
              className={`hit ${clickable ? 'clickable' : ''}`}
              role={clickable ? 'button' : undefined}
              aria-label={clickable ? `${p.ref} ${info.name ?? ''}` : undefined}
              tabIndex={clickable ? 0 : undefined}
              onMouseMove={enter(p.ref)}
              onMouseLeave={leave}
              onClick={clickable ? click(p.ref) : undefined}
              onDoubleClick={clickable ? dbl(p.ref) : undefined}
              onKeyDown={clickable ? (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); onSelect!(info.comp!, p.ref); } } : undefined}
            />
          );
        })}

        {/* test points named in an open question */}
        {PARTS.filter((p) => markRefs.has(p.ref) && p.w < 3).map((p, i) => {
          const t = `${p.ref} · ${p.label}`;
          const fs = view ? Math.max(1.6, view.w / 30) : 1.6;
          const w = t.length * fs * 0.6 + fs * 1.25;
          const h = fs * 2;
          const ty = i % 2 ? p.y + 1.8 + fs : p.y - 1.8 - fs - h; // alternate above/below so neighbouring points stay readable
          return (
            <g key={'t' + p.ref} pointerEvents="none">
              <circle cx={p.x} cy={p.y} r={1.6} className="mark-test" />
              <rect x={p.x - w / 2} y={ty} width={w} height={h} rx={h / 2} className="tp-tag" />
              <text x={p.x} y={ty + h * 0.69} fontSize={fs} textAnchor="middle" className="tp-tag-t">{t}</text>
            </g>
          );
        })}
        {/* selection and test marks */}
        {PARTS.filter((p) => selRefs.has(p.ref) || (markRefs.has(p.ref) && p.w >= 3)).map((p) => (
          <rect
            key={'m' + p.ref}
            x={p.x - p.w / 2 - 0.7} y={p.y - p.h / 2 - 0.7} width={p.w + 1.4} height={p.h + 1.4} rx={1.3}
            className={markRefs.has(p.ref) ? 'mark-test' : 'mark-sel'} pointerEvents="none"
          />
        ))}

        {frame && <rect x={frame.x} y={frame.y} width={frame.w} height={frame.h} rx={1.5} className="zoom-frame" pointerEvents="none" />}

        {/* labels for marked parts (zoomed views) */}
        {tags && PARTS.filter((p) => markRefs.has(p.ref) && p.w >= 3).map((p) => {
          const name = PART_INFO[p.ref]?.name ?? p.label;
          const t = name && name !== p.ref ? `${p.ref} · ${name}` : p.ref;
          const fs = view ? Math.max(1.6, view.w / 30) : 1.6;
          const w = t.length * fs * 0.6 + fs * 1.4;
          const h = fs * 2;
          const above = p.y - p.h / 2 - h - 1 > (view?.y ?? -4);
          const ty = above ? p.y - p.h / 2 - h - 1 : p.y + p.h / 2 + 1;
          // keep the label inside the visible area
          const lo = (view?.x ?? VB.x) + 0.8;
          const hi = (view ? view.x + view.w : VB.x + VB.w) - 0.8;
          const cx = Math.min(Math.max(p.x, lo + w / 2), hi - w / 2);
          return (
            <g key={'l' + p.ref} pointerEvents="none">
              <rect x={cx - w / 2} y={ty} width={w} height={h} rx={h / 2} className="tp-tag" />
              <text x={cx} y={ty + h * 0.69} fontSize={fs} textAnchor="middle" className="tp-tag-t">{t}</text>
            </g>
          );
        })}

        {/* state badges */}
        {!still && !view && PARTS.filter((p) => PART_INFO[p.ref]?.side).map((p) => (
          <Badge key={'b' + p.ref} p={p} live={live} sel={selRefs.has(p.ref)} test={markRefs.has(p.ref)}
            onClick={interactive ? click(p.ref) : undefined} onDoubleClick={interactive ? dbl(p.ref) : undefined} onHover={enter(p.ref)} onLeave={leave} />
        ))}
      </svg>
      {hover && <Tip live={live} refName={hover.ref} x={hover.x} y={hover.y} w={wrap.current?.clientWidth ?? 0} h={wrap.current?.clientHeight ?? 0} />}
    </div>
  );
});

// ---------- badges ----------

const FS = 1.6;
const CW = FS * 0.6; // JetBrains Mono advance

function Badge({ p, live, sel, test, onClick, onDoubleClick, onHover, onLeave }: {
  p: Part; live: Live; sel: boolean; test: boolean; onClick?(e: RME): void; onDoubleClick?(e: RME): void; onHover(e: RME): void; onLeave(): void;
}) {
  const side = PART_INFO[p.ref].side!;
  const text = live.val[p.ref] ?? p.ref;
  const res = live.results[p.ref];
  const st = live.st[p.ref] ?? 'off';
  const w = text.length * CW + 2.2 + (res ? 1.9 : 0);
  const h = 2.8;
  let x: number;
  let y: number;
  if (side === 'l') { x = -0.7 - w; y = p.y - h / 2; }
  else if (side === 'r') { x = 68.7; y = p.y - h / 2; }
  else if (side === 'b') { x = p.x - w / 2; y = 90.7; }
  else if (side === 't') { x = p.x - w / 2; y = -h - 0.7; }
  else { x = p.x - w / 2; y = p.y + p.h / 2 - h - 2.2; }
  const lead = side === 'l' ? `M${x + w} ${p.y} H${p.x - p.w / 2}` : side === 'r' ? `M${x} ${p.y} H${p.x + p.w / 2}` : side === 'b' ? `M${p.x} ${y} V${p.y + p.h / 2}` : side === 't' ? `M${p.x} ${y + h} V${p.y - p.h / 2}` : '';
  return (
    <g className={`badge b-${st} ${sel ? 'sel' : ''} ${test ? 'test' : ''} ${onClick ? 'clickable' : ''}`} onClick={onClick} onDoubleClick={onDoubleClick} onMouseMove={onHover} onMouseLeave={onLeave}>
      {lead && <path d={lead} className="badge-lead" />}
      <rect x={x} y={y} width={w} height={h} rx={h / 2} className="badge-bg" />
      {res && <circle cx={x + 1.6} cy={y + h / 2} r={0.6} className={`ldot ldot-${res}`} />}
      <text x={x + 1.1 + (res ? 1.9 : 0)} y={y + h / 2 + FS * 0.36} fontSize={FS} className="badge-t">{text}</text>
    </g>
  );
}

// ---------- tooltip ----------

function Tip({ live, refName, x, y, w, h }: { live: Live; refName: string; x: number; y: number; w: number; h: number }) {
  const p = BY_REF[refName];
  const info = PART_INFO[refName];
  const conn = CONNECTORS[refName];
  const left = x > w - 250;
  const up = y > h - 260;
  const res = live.results[refName] as ResKey | undefined;
  const val = live.val[refName];
  const desc = PART_DESC[refName];
  return (
    <div className="btip" style={{ left: left ? undefined : x + 14, right: left ? w - x + 14 : undefined, top: up ? undefined : y + 14, bottom: up ? h - y + 14 : undefined }}>
      <div className="btip-h">
        <b>{refName}</b>
        <span>{info?.name ?? p.label}</span>
      </div>
      {(conn?.part ?? info?.note) && <div className="btip-n">{conn?.part ?? info?.note}</div>}
      {desc && <div className="btip-n">{desc}</div>}
      {p.kind === 'tp' && <div className="btip-n">Testpunkt · Netz <span className="mono">{p.label}</span></div>}
      {p.kind === 'tp' && TP_EXPECT[p.label] && <div className="btip-n">Erwartet: {TP_EXPECT[p.label]}</div>}
      {(val || info?.side) && <div className="btip-kv"><span>Jetzt</span><b>{val ?? '–'}</b></div>}
      {info?.side && <div className="btip-kv"><span>Letzter Test</span><b>{RES_TIP[res ?? 'none'].split('\n')[0]}</b></div>}
      {conn && (
        <div className="btip-pins">
          {conn.pins.map((pin) => <span key={pin.n} className={`pk-${pin.kind}`}><i>{pin.n}</i>{pin.net}</span>)}
        </div>
      )}
      {conn ? <div className="btip-hint">Klick: Inspektor · Doppelklick: Pinbelegung</div> : info?.comp ? <div className="btip-hint">Klick: im Inspektor öffnen</div> : null}
    </div>
  );
}
