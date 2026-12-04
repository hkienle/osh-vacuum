import { useEffect, useRef, useState, type CSSProperties, type ReactNode } from 'react';
import { num } from '../lib/fmt';
import { RES_TIP } from '../lib/tips';

export type Lvl = 'ok' | 'warn' | 'bad' | 'off' | 'on' | 'accent' | 'muted';
export type ResSt = 'pass' | 'fail' | 'incomplete' | 'run' | 'ask';

const cx = (...c: (string | false | null | undefined)[]) => c.filter(Boolean).join(' ');

// ---------- values ----------

/** Value with fixed decimals, tabular digits, fixed width and unit. */
export function Num({ v, d = 1, unit, w, size, lvl }: { v: unknown; d?: number; unit?: string; w?: number; size?: 'lg' | 'xl'; lvl?: Lvl }) {
  return (
    <span className={cx('num', size && 'num-' + size, lvl && 'txt-' + lvl)}>
      <span className="num-v" style={w ? { minWidth: `${w}ch` } : undefined}>{num(v, d)}</span>
      {unit && <span className="num-u">{unit}</span>}
    </span>
  );
}

/** Large readout with a label above. */
export function Readout({ l, children, sub, tip }: { l: ReactNode; children: ReactNode; sub?: ReactNode; tip?: string }) {
  return (
    <div className="readout" data-tip={tip}>
      <span className="readout-l">{l}</span>
      <span className="readout-v">{children}</span>
      {sub !== undefined && <span className="readout-s">{sub}</span>}
    </div>
  );
}

const RES_LVL: Record<string, string> = { pass: 'ok', fail: 'bad', incomplete: 'warn', run: 'accent', ask: 'warn' };
const RES_TXT: Record<string, string> = { pass: 'PASS', fail: 'FAIL', incomplete: 'unvollständig', run: 'läuft', ask: 'wartet auf Antwort' };

export function Dot({ st, title, pulse }: { st?: ResSt | Lvl; title?: string; pulse?: boolean }) {
  const cls = st ? RES_LVL[st] ?? st : 'none';
  const def = !st ? RES_TIP.none : st in RES_TIP ? RES_TIP[st as keyof typeof RES_TIP] : undefined;
  return <span className={cx('dot', 'dot-' + cls, (pulse || st === 'run' || st === 'ask') && 'dot-pulse')} data-tip={title ?? def ?? RES_TXT[st!]} />;
}

export function ResultTag({ st, title }: { st?: ResSt; title?: string }) {
  if (!st) return <span className="restag restag-none" data-tip={title ?? RES_TIP.none}>ungeprüft</span>;
  return <span className={`restag restag-${RES_LVL[st]}`} data-tip={title ?? RES_TIP[st]}>{st === 'incomplete' ? 'UNVOLLST.' : st === 'ask' ? 'FRAGE' : RES_TXT[st]}</span>;
}

export function Lamp({ on, lvl = 'ok', label, title }: { on: boolean; lvl?: Lvl; label?: ReactNode; title?: string }) {
  return (
    <span className="lamp" data-tip={title}>
      <span className={cx('lamp-led', on && 'lamp-' + lvl)} />
      {label && <span className="lamp-l">{label}</span>}
    </span>
  );
}

export function Chip({ lvl = 'muted', children, title }: { lvl?: Lvl; children: ReactNode; title?: string }) {
  return <span className={`chip chip-${lvl}`} data-tip={title}>{children}</span>;
}

// ---------- controls ----------

export function Toggle({ on, onChange, disabled, title, busy, label, lvl }: {
  on: boolean; onChange(v: boolean): void; disabled?: boolean; title?: string; busy?: boolean; label?: string; lvl?: 'warn';
}) {
  return (
    <button
      type="button" role="switch" aria-checked={on} aria-label={label}
      className={cx('toggle', on && 'on', busy && 'busy', lvl && 'toggle-' + lvl)}
      disabled={disabled} data-tip={title ?? (on ? 'An · Klick: aus' : 'Aus · Klick: an')}
      onClick={() => onChange(!on)}
    >
      <span className="knob" />
    </button>
  );
}

export interface SegOpt<T extends string | number> { v: T; label: ReactNode; title?: string; disabled?: boolean }

export function Seg<T extends string | number>({ value, options, onChange, full, tip }: { value: T | undefined; options: SegOpt<T>[]; onChange(v: T): void; full?: boolean; tip?: string }) {
  return (
    <div className={cx('seg', full && 'seg-full')} role="radiogroup" data-tip={tip}>
      {options.map((o) => (
        <button
          key={String(o.v)} type="button" role="radio" aria-checked={value === o.v}
          className={value === o.v ? 'active' : ''} data-tip={o.title} disabled={o.disabled}
          onClick={() => onChange(o.v)}
        >
          {o.label}
        </button>
      ))}
    </div>
  );
}

const clamp = (v: number, lo?: number, hi?: number) => Math.min(hi ?? Infinity, Math.max(lo ?? -Infinity, v));
const roundStep = (v: number, step: number) => Math.round(Math.round(v / step) * step * 1e6) / 1e6;
const show = (v: number | null | undefined) => (v == null ? '' : String(v).replace('.', ','));

/** Number input: Enter/blur commits, arrows step, dragging the unit scrubs. */
export function NumField({ value, onCommit, min, max, step = 1, unit, w = 6, title, disabled }: {
  value: number | null | undefined; onCommit(v: number): void; min?: number; max?: number; step?: number; unit?: string; w?: number; title?: string; disabled?: boolean;
}) {
  const [text, setText] = useState(show(value));
  const [focus, setFocus] = useState(false);
  const [scrub, setScrub] = useState(false);
  const drag = useRef<{ x: number; v: number } | null>(null);
  useEffect(() => {
    if (!focus && !scrub) setText(show(value));
  }, [value, focus, scrub]);
  const parse = () => parseFloat(text.replace(',', '.'));
  const u = unit ? ` ${unit}` : '';
  const range = min !== undefined || max !== undefined ? `Bereich: ${show(min ?? null) || '…'} – ${show(max ?? null) || '…'}${u}` : undefined;
  const tipText = [title ?? 'Zahlenwert', range, `Schritt: ${show(step)}${u} (Shift ×10)`, 'Enter übernimmt, Esc verwirft', 'Einheit ziehen: Wert schieben'].filter(Boolean).join('\n');
  const commit = (v = parse()) => {
    if (!Number.isFinite(v)) return setText(show(value));
    const c = clamp(v, min, max);
    setText(show(c));
    if (c !== value) onCommit(c);
  };
  return (
    <span className={cx('field', disabled && 'disabled', scrub && 'scrub')} data-tip={tipText}>
      <input
        className="field-in" style={{ width: `calc(${w}ch + 14px)` }} inputMode="decimal" value={text} disabled={disabled}
        onFocus={(e) => { setFocus(true); e.currentTarget.select(); }}
        onBlur={() => { setFocus(false); commit(); }}
        onChange={(e) => setText(e.target.value)}
        onKeyDown={(e) => {
          if (e.key === 'Enter') (e.target as HTMLInputElement).blur();
          if (e.key === 'Escape') { setText(show(value)); (e.target as HTMLInputElement).blur(); }
          if (e.key === 'ArrowUp' || e.key === 'ArrowDown') {
            e.preventDefault();
            const k = (e.shiftKey ? 10 : 1) * step * (e.key === 'ArrowUp' ? 1 : -1);
            setText(show(clamp(roundStep((parse() || 0) + k, step), min, max)));
          }
        }}
      />
      <span
        className="field-u"
        onPointerDown={(e) => {
          if (disabled) return;
          e.currentTarget.setPointerCapture(e.pointerId);
          drag.current = { x: e.clientX, v: Number.isFinite(parse()) ? parse() : value ?? 0 };
          setScrub(true);
        }}
        onPointerMove={(e) => {
          if (!drag.current) return;
          const dx = e.clientX - drag.current.x;
          setText(show(clamp(roundStep(drag.current.v + Math.round(dx / 4) * step, step), min, max)));
        }}
        onPointerUp={() => {
          if (!drag.current) return;
          drag.current = null;
          setScrub(false);
          commit();
        }}
      >
        {unit ?? '↔'}
      </span>
    </span>
  );
}

/** Thin range slider; sends while dragging (throttled), and the final value on release. */
export function Slider({ value, onCommit, min, max, step = 1, unit, w = 4, title, disabled, live = true }: {
  value: number; onCommit(v: number): void; min: number; max: number; step?: number; unit?: string; w?: number; title?: string; disabled?: boolean; live?: boolean;
}) {
  const [v, setV] = useState(value);
  const [drag, setDrag] = useState(false);
  const sent = useRef(value);
  const last = useRef(0);
  const timer = useRef<ReturnType<typeof setTimeout> | null>(null);
  useEffect(() => {
    if (!drag) { setV(value); sent.current = value; }
  }, [value, drag]);
  useEffect(() => () => { if (timer.current) clearTimeout(timer.current); }, []);
  const send = (x: number) => {
    if (timer.current) { clearTimeout(timer.current); timer.current = null; }
    if (x === sent.current) return;
    sent.current = x;
    last.current = Date.now();
    onCommit(x);
  };
  const change = (x: number) => {
    setV(x);
    if (!live) return;
    const wait = SLIDER_MS - (Date.now() - last.current);
    if (wait <= 0) send(x);
    else {
      if (timer.current) clearTimeout(timer.current);
      timer.current = setTimeout(() => send(x), wait);
    }
  };
  const done = () => {
    setDrag(false);
    send(v);
  };
  const p = ((v - min) / (max - min)) * 100;
  return (
    <span className="slider" data-tip={[title ?? 'Schieberegler', `Bereich: ${min} – ${max}${unit ? ' ' + unit : ''}`, live ? 'Wird beim Ziehen direkt gesendet' : 'Wird beim Loslassen gesendet'].join('\n')}>
      <input
        type="range" min={min} max={max} step={step} value={v} disabled={disabled}
        style={{ '--p': `${p}%` } as CSSProperties}
        onPointerDown={() => setDrag(true)}
        onChange={(e) => change(Number(e.target.value))}
        onPointerUp={done}
        onKeyUp={done}
      />
      <Num v={v} d={0} unit={unit} w={w} />
    </span>
  );
}
const SLIDER_MS = 60;

export function ColorField({ value, onCommit, title }: { value: string; onCommit(hex: string): void; title?: string }) {
  return (
    <label className="color" data-tip={title ?? `Farbe #${value.replace('#', '')}\nKlick: Farbwähler`} style={{ '--c': '#' + value.replace('#', '') } as CSSProperties}>
      <input type="color" value={'#' + value.replace('#', '')} onChange={(e) => onCommit(e.target.value.slice(1))} />
    </label>
  );
}

export function Select<T extends string | number>({ value, options, onChange, title, disabled, w }: {
  value: T; options: { v: T; label: string; disabled?: boolean; title?: string }[]; onChange(v: T): void; title?: string; disabled?: boolean; w?: number;
}) {
  return (
    <select
      className="select" value={String(value)} data-tip={title} disabled={disabled}
      style={w ? { width: `${w}ch` } : undefined}
      onChange={(e) => {
        const o = options.find((x) => String(x.v) === e.target.value);
        if (o) onChange(o.v);
      }}
    >
      {options.map((o) => <option key={String(o.v)} value={String(o.v)} disabled={o.disabled} title={o.title}>{o.label}</option>)}
    </select>
  );
}

export function TextField({ value, onChange, onEnter, w = 20, placeholder, title, mono, maxLength }: {
  value: string; onChange(v: string): void; onEnter?(): void; w?: number; placeholder?: string; title?: string; mono?: boolean; maxLength?: number;
}) {
  return (
    <input
      className={cx('text', mono && 'mono')} style={{ width: `${w}ch` }} value={value} placeholder={placeholder} data-tip={title} maxLength={maxLength}
      onChange={(e) => onChange(e.target.value)} onKeyDown={(e) => e.key === 'Enter' && onEnter?.()}
    />
  );
}

/** Button that shows a busy state while its async action runs. */
export function Btn({ onClick, children, kind, title, disabled, sm, icon }: {
  onClick(): Promise<unknown> | unknown; children?: ReactNode; kind?: 'primary' | 'danger' | 'ghost' | 'ok' | 'bad'; title?: string; disabled?: boolean; sm?: boolean; icon?: ReactNode;
}) {
  const [busy, setBusy] = useState(false);
  return (
    <button
      type="button" className={cx('btn', kind && 'btn-' + kind, sm && 'btn-sm', busy && 'busy')}
      data-tip={title} disabled={disabled || busy}
      onClick={async () => {
        setBusy(true);
        try {
          await onClick();
        } finally {
          setBusy(false);
        }
      }}
    >
      {icon}
      {children}
    </button>
  );
}

// ---------- layout ----------

/** Inspector section: small caps title, optional right side, hairline on top. */
export function Section({ title, right, children, className }: { title?: ReactNode; right?: ReactNode; children: ReactNode; className?: string }) {
  return (
    <section className={cx('sec', className)}>
      {(title || right) && (
        <header className="sec-h">
          <h3>{title}</h3>
          <div className="sec-r">{right}</div>
        </header>
      )}
      {children}
    </section>
  );
}

/** One parameter per line: label left, control right. */
export function Row({ l, sub, children, title, right }: { l: ReactNode; sub?: ReactNode; children?: ReactNode; title?: string; right?: ReactNode }) {
  return (
    <div className="prow" data-tip={title}>
      <span className="prow-l">{l}{sub && <span className="prow-sub">{sub}</span>}</span>
      <span className="prow-c">{children}</span>
      {right !== undefined && <span className="prow-r">{right}</span>}
    </div>
  );
}

/** Dense measurement list (label, value, optional spark). */
export function Meas({ l, children, spark, title, onClick }: { l: ReactNode; children: ReactNode; spark?: ReactNode; title?: string; onClick?(): void }) {
  return (
    <div className={cx('meas', onClick && 'meas-click')} data-tip={title} onClick={onClick}>
      <span className="meas-l">{l}</span>
      <span className="meas-s">{spark}</span>
      <span className="meas-v">{children}</span>
    </div>
  );
}
