// Live visualisations for input devices.
import { num } from '../lib/fmt';

export function SliderBar({ pos, max = 1023 }: { pos: number | undefined; max?: number }) {
  const p = typeof pos === 'number' ? Math.max(0, Math.min(1, pos / max)) : 0;
  return (
    <div className="bar" data-tip={`Position ${pos ?? '–'} / ${max}`}>
      <span style={{ width: `${p * 100}%` }} />
    </div>
  );
}

export function Pads({ mask, filt, size }: { mask: number | undefined; filt?: number[]; size?: 'sm' }) {
  return (
    <div className="pads" style={size === 'sm' ? { gap: 4, maxWidth: 240 } : undefined}>
      {Array.from({ length: 12 }, (_, i) => (
        <div key={i} data-tip={`Pad ${i}\n${mask !== undefined && mask & (1 << i) ? 'berührt' : 'frei'}${filt?.[i] !== undefined ? `\nGefilterter Wert: ${filt[i]}` : ''}`} className={`pad ${mask !== undefined && mask & (1 << i) ? 'on' : ''}`} style={size === 'sm' ? { borderRadius: 5, fontSize: 11 } : undefined}>
          {i}
          {filt && size !== 'sm' && <small>{filt[i] ?? '–'}</small>}
        </div>
      ))}
    </div>
  );
}

export function Dial({ pos, btn, size = 120 }: { pos: number | undefined; btn?: boolean; size?: number }) {
  const a = ((pos ?? 0) % 24) * 15 - 90; // 24 detents
  const r = size / 2 - 8;
  const c = size / 2;
  const x = c + r * 0.75 * Math.cos((a * Math.PI) / 180);
  const y = c + r * 0.75 * Math.sin((a * Math.PI) / 180);
  return (
    <svg className="dial" width={size} height={size} viewBox={`0 0 ${size} ${size}`}>
      {Array.from({ length: 24 }, (_, i) => {
        const t = ((i * 15 - 90) * Math.PI) / 180;
        return <line key={i} x1={c + (r + 2) * Math.cos(t)} y1={c + (r + 2) * Math.sin(t)} x2={c + (r + 6) * Math.cos(t)} y2={c + (r + 6) * Math.sin(t)} stroke="var(--line-2)" strokeWidth="1.5" />;
      })}
      <circle cx={c} cy={c} r={r} fill={btn ? 'var(--accent-weak)' : 'var(--surface-2)'} stroke={btn ? 'var(--accent)' : 'var(--line-2)'} strokeWidth="1.5" />
      <line x1={c} y1={c} x2={x} y2={y} stroke="var(--accent)" strokeWidth="3" strokeLinecap="round" />
      <circle cx={c} cy={c} r="4" fill="var(--accent)" />
      <text x={c} y={c + r * 0.55} textAnchor="middle" fontSize="12" fill="var(--text-2)" style={{ fontVariantNumeric: 'tabular-nums' }}>{pos ?? '–'}</text>
    </svg>
  );
}

/** Bubble level from accelerometer x/y in g. */
export function Bubble({ ax, ay, size = 120 }: { ax: number | undefined; ay: number | undefined; size?: number }) {
  const c = size / 2;
  const r = c - 6;
  const k = r / 0.5; // full scale ±0.5 g
  const bx = c + Math.max(-r, Math.min(r, -(ax ?? 0) * k));
  const by = c + Math.max(-r, Math.min(r, (ay ?? 0) * k));
  const tilt = Math.atan(Math.hypot(ax ?? 0, ay ?? 0)) * (180 / Math.PI);
  return (
    <svg className="bubble" width={size} height={size} viewBox={`0 0 ${size} ${size}`}>
      <title>{`Neigung ${num(tilt, 1)}°`}</title>
      <circle cx={c} cy={c} r={r} fill="var(--surface-2)" stroke="var(--line-2)" />
      <circle cx={c} cy={c} r={r / 3} fill="none" stroke="var(--line-2)" strokeDasharray="3 3" />
      <line x1={c - r} y1={c} x2={c + r} y2={c} stroke="var(--line)" />
      <line x1={c} y1={c - r} x2={c} y2={c + r} stroke="var(--line)" />
      <circle cx={bx} cy={by} r="9" fill="var(--accent)" opacity="0.85" />
      <text x={c} y={size - 12} textAnchor="middle" fontSize="11" fill="var(--text-2)">{num(tilt, 1)}°</text>
    </svg>
  );
}

export function Bits({ value, onToggle }: { value: number | undefined; onToggle?(bit: number): void }) {
  return (
    <div className="row" style={{ gap: 6 }}>
      {Array.from({ length: 8 }, (_, i) => 7 - i).map((b) => {
        const on = value !== undefined && (value & (1 << b)) !== 0;
        return (
          <button key={b} className={`pad ${on ? 'on' : ''}`} style={{ width: 40, cursor: onToggle ? 'pointer' : 'default' }} onClick={() => onToggle?.(b)} data-tip={`P${b} · ${on ? 'high' : 'low'}${onToggle ? '\nKlick: umschalten' : ''}`}>
            P{b}
          </button>
        );
      })}
    </div>
  );
}
