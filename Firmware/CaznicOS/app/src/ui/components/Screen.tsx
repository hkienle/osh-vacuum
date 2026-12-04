/**
 * A monochrome display as the device draws it: the device's screens code compiled to WebAssembly (@caznic/sim/gfx)
 * renders the view, a canvas shows its pixels. Used by the dashboard's display mirror and the inspector's preview.
 */
import { useEffect, useRef, useState } from 'react';
import { loadScreens, type ScreenRenderer, type ScreenType, type ScreenView } from '@caznic/sim/gfx';
import s from './display.module.css';

export type { ScreenType, ScreenView };

let loaded: ScreenRenderer | null = null;

/** The renderer once it is loaded; null before, and when it is not built. */
export function useScreenRenderer(): ScreenRenderer | null {
  const [renderer, setRenderer] = useState(loaded);
  useEffect(() => {
    if (renderer) return;
    let live = true;
    loadScreens().then(
      (r) => {
        loaded = r;
        if (live) setRenderer(r);
      },
      () => undefined,
    );
    return () => {
      live = false;
    };
  }, [renderer]);
  return renderer;
}

/** What a view says, for screen readers and tooltips: its texts in order. */
export function viewText(view: ScreenView): string {
  if (!view.on) return 'Off';
  if (view.mode === 'note') return view.note ?? '';
  if (view.mode === 'menu') return (view.menu?.rows ?? []).map(([label, value]) => (value ? `${label} ${value}` : label)).join(', ');
  const screen = view.screen;
  const texts = [...(screen?.slots ?? []).filter(Boolean), ...(screen?.bar != null ? [`${Math.round(screen.bar)} %`] : [])];
  return texts.join(', ');
}

/** Whether the page can draw on a canvas (not in jsdom, which has no 2D context). */
const canDraw = typeof navigator === 'undefined' || !navigator.userAgent.includes('jsdom');

export function Screen({ view, width, height, label }: { view: ScreenView; width: number; height: number; label?: string }) {
  const canvas = useRef<HTMLCanvasElement>(null);
  const renderer = useScreenRenderer();
  useEffect(() => {
    const el = canvas.current;
    const ctx = el && canDraw ? el.getContext('2d') : null;
    if (!el || !ctx || !renderer) return;
    const px = renderer.render(view, width, height);
    const style = getComputedStyle(el);
    const lit = rgb(style.getPropertyValue('--screen-lit'), [223, 240, 255]);
    const dark = rgb(style.getPropertyValue('--screen-bg'), [11, 11, 11]);
    const image = ctx.createImageData(width, height);
    for (let i = 0; i < width * height; i++) image.data.set([...(px?.[i] ? lit : dark), 255], i * 4);
    ctx.putImageData(image, 0, 0);
  }, [renderer, view, width, height]);
  return (
    <canvas
      ref={canvas}
      className={s.screen}
      width={width}
      height={height}
      style={{ aspectRatio: `${width} / ${height}` }}
      role="img"
      aria-label={label ?? `Display: ${viewText(view) || 'empty'}`}
    />
  );
}

/** "#dff0ff" → [223, 240, 255]; the fallback for anything else. */
function rgb(hex: string, fallback: [number, number, number]): [number, number, number] {
  const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(hex.trim());
  return m ? [parseInt(m[1]!, 16), parseInt(m[2]!, 16), parseInt(m[3]!, 16)] : fallback;
}
