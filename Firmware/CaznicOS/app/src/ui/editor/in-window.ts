/**
 * Keeps a floating menu (the add menu, a context menu, "Connect to…") inside the window: it opens down-right of the
 * pointer, is measured once drawn and whenever its size changes, and goes up or left of the pointer where it would not
 * fit, else against the window's edge.
 */
import { useLayoutEffect, useState, type RefObject } from 'react';

type Point = { x: number; y: number };

const MARGIN = 8;

/** Where a box of `size` opened at `client` fits into a window of `win`. */
export function placeInWindow(client: Point, size: { width: number; height: number }, win: { width: number; height: number }): { left: number; top: number } {
  const axis = (at: number, extent: number, room: number): number => {
    if (at + extent <= room - MARGIN) return at; // down or right of the pointer
    if (at - extent >= MARGIN) return at - extent; // up or left of it
    return Math.max(MARGIN, room - MARGIN - extent); // against the far edge, never past the near one
  };
  return { left: axis(client.x, size.width, win.width), top: axis(client.y, size.height, win.height) };
}

/** The position style of a menu opened at `client`. */
export function useInWindow(ref: RefObject<HTMLElement | null>, client: Point): { left: number; top: number } {
  const [at, setAt] = useState({ left: client.x, top: client.y });
  useLayoutEffect(() => {
    const el = ref.current;
    if (!el) return;
    const place = () => {
      const next = placeInWindow(client, { width: el.offsetWidth, height: el.offsetHeight }, { width: window.innerWidth, height: window.innerHeight });
      setAt((prev) => (prev.left === next.left && prev.top === next.top ? prev : next));
    };
    place();
    // A search that lists more or fewer entries, or "Connect to…" replacing the menu, changes its height.
    const observer = typeof ResizeObserver === 'undefined' ? null : new ResizeObserver(place);
    observer?.observe(el);
    window.addEventListener('resize', place);
    return () => {
      observer?.disconnect();
      window.removeEventListener('resize', place);
    };
  }, [ref, client.x, client.y]);
  return at;
}
