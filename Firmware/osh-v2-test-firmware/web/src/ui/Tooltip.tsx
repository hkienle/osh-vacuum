import { useEffect, useLayoutEffect, useRef, useState } from 'react';

/**
 * One global tooltip for the whole UI.
 * Any element with `data-tip` (or a plain `title`, which is converted on first hover so the slow native tooltip
 * never shows) gets a styled tooltip after a short delay. Text format: first line = heading, further lines = details;
 * a line "a: b" is rendered as a key/value row.
 */
export function TooltipLayer() {
  const [tip, setTip] = useState<{ text: string; x: number; y: number; below: boolean; top: number; bottom: number } | null>(null);
  const timer = useRef<number | undefined>(undefined);
  const cur = useRef<Element | null>(null);

  useEffect(() => {
    const find = (t: EventTarget | null): HTMLElement | null => {
      let el = t instanceof Element ? (t as HTMLElement) : null;
      while (el && el !== document.body) {
        if (el.hasAttribute('title') && el.getAttribute('title')) {
          el.setAttribute('data-tip', el.getAttribute('title')!);
          el.removeAttribute('title');
        }
        if (el.getAttribute('data-tip')) return el;
        el = el.parentElement;
      }
      return null;
    };
    const show = (el: HTMLElement) => {
      const r = el.getBoundingClientRect();
      const below = r.top < 140;
      setTip({ text: el.getAttribute('data-tip')!, x: r.left + r.width / 2, y: below ? r.bottom + 8 : r.top - 8, below, top: r.top, bottom: r.bottom });
    };
    const over = (e: PointerEvent) => {
      const el = find(e.target);
      if (el === cur.current) return;
      cur.current = el;
      window.clearTimeout(timer.current);
      if (!el) { setTip(null); return; }
      timer.current = window.setTimeout(() => show(el), tip ? 60 : 350);
    };
    const hide = () => { window.clearTimeout(timer.current); cur.current = null; setTip(null); };
    document.addEventListener('pointerover', over);
    document.addEventListener('pointerdown', hide, true);
    document.addEventListener('scroll', hide, true);
    window.addEventListener('blur', hide);
    return () => {
      document.removeEventListener('pointerover', over);
      document.removeEventListener('pointerdown', hide, true);
      document.removeEventListener('scroll', hide, true);
      window.removeEventListener('blur', hide);
    };
  }, [tip]);

  // keep the box inside the viewport: measured once per tip, shifted sideways and flipped above/below if needed
  const box = useRef<HTMLDivElement>(null);
  const [pos, setPos] = useState<{ tip: object; dx: number; below: boolean; y: number } | null>(null);
  useLayoutEffect(() => {
    if (!tip || !box.current || pos?.tip === tip) return;
    const r = box.current.getBoundingClientRect();
    const pad = 8;
    const dx = r.left < pad ? pad - r.left : r.right > window.innerWidth - pad ? window.innerWidth - pad - r.right : 0;
    let { below, y } = tip;
    if (!below && r.top < pad && tip.bottom + 8 + r.height < window.innerHeight - pad) { below = true; y = tip.bottom + 8; }
    else if (below && r.bottom > window.innerHeight - pad && tip.top - 8 - r.height > pad) { below = false; y = tip.top - 8; }
    setPos({ tip, dx, below, y });
  }, [tip, pos]);

  if (!tip) return null;
  const [head, ...rest] = tip.text.split('\n');
  const p = pos?.tip === tip ? pos : null;
  return (
    <div
      ref={box}
      className={`tip ${(p ? p.below : tip.below) ? 'below' : ''}`}
      style={{ left: tip.x + (p?.dx ?? 0), top: p ? p.y : tip.y, visibility: p ? undefined : 'hidden' }}
      role="tooltip"
    >
      <div className="tip-h">{head}</div>
      {rest.length > 0 && (
        <div className="tip-b">
          {rest.map((l, i) => {
            const m = /^([^:]{1,22}):\s(.+)$/.exec(l);
            return m ? <div key={i} className="tip-kv"><span>{m[1]}</span><b>{m[2]}</b></div> : <div key={i} className="tip-l">{l}</div>;
          })}
        </div>
      )}
    </div>
  );
}
