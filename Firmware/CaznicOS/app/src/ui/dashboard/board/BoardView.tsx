/**
 * The board: the largest element of the dashboard (PLAN §9.5). The KiCad render is an SVG <image> in a 68 × 90 mm
 * viewBox, so the part rectangles from `geometry.ts` sit exactly on it. Hotspots carry the state rings; pointing at
 * one raises its connector card, clicking pins the card and selects the modules that use the connector.
 */
import { useEffect, useMemo, useRef, useState, type KeyboardEvent, type ReactNode } from 'react';
import s from './board.module.css';
import boardImage from './board-top.webp';
import { BOARD, PARTS, type Part } from './geometry';
import { CONNECTORS, ONBOARD_BUTTONS } from './connectors';
import { boardUsage, ringState, type NodeUse, type RingState } from './usage';
import { ConnectorCard } from './ConnectorCard';
import { useStore } from '../../../state/store';
import { useLivePixels, useLiveValue } from '../../../state/live';
import { useExpert } from '../../hooks';
import { act } from '../../../api';

const HIDE_DELAY_MS = 160;

/**
 * Interactive places: connectors and the on-board buttons. The unpopulated header J40 only in Expert mode, or when a
 * module of the configuration is on it.
 */
export function interactiveParts(expert: boolean, usage: ReadonlyMap<string, readonly NodeUse[]>): Part[] {
  const j40 = expert || (usage.get('J40')?.length ?? 0) > 0;
  return PARTS.filter((p) => (p.ref in CONNECTORS || p.ref in ONBOARD_BUTTONS) && (j40 || p.ref !== 'J40'));
}

export function BoardView() {
  const expert = useExpert();
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const usage = useMemo(() => boardUsage(doc, catalog), [doc, catalog]);
  const motorNode = doc.nodes.find((n) => n.type === 'motor')?.id ?? null;
  const rings = useRings(usage);
  const { open, pinned, hover, leave, keepOpen, togglePin, close } = useCardState();
  const parts = interactiveParts(expert, usage);
  const openPart = open ? PARTS.find((p) => p.ref === open) : undefined;

  const onClick = (part: Part) => {
    togglePin(part.ref);
    const users = usage.get(part.ref) ?? [];
    if (users.length > 0 && pinned !== part.ref) void act('ui.select', { nodes: users.map((u) => u.node) });
  };

  return (
    <div className={s.board} onPointerDown={(e) => e.target === e.currentTarget && close()}>
      <svg className={s.svg} viewBox={`0 0 ${BOARD.w} ${BOARD.h}`} role="group" aria-label="Main board" onPointerDown={(e) => e.target instanceof SVGImageElement && close()}>
        <image className={s.image} href={boardImage} x={0} y={0} width={BOARD.w} height={BOARD.h} preserveAspectRatio="none" />
        <LedGlow />
        {parts.map((part) => (
          <Hotspot
            key={part.ref}
            part={part}
            ring={rings(part.ref)}
            users={usage.get(part.ref) ?? []}
            open={open === part.ref}
            onEnter={() => hover(part.ref)}
            onLeave={leave}
            onClick={() => onClick(part)}
          />
        ))}
      </svg>
      {openPart && (
        <CardAnchor part={openPart} onEnter={keepOpen} onLeave={leave}>
          <ConnectorCard place={openPart.ref} users={usage.get(openPart.ref) ?? []} motorNode={motorNode} pinned={pinned === openPart.ref} />
        </CardAnchor>
      )}
      <span className={`label ${s.hint}`}>Point at a connector for details</span>
    </div>
  );
}

// ---------------------------------------------------------------------------------------------------------------------

interface HotspotProps {
  part: Part;
  ring: RingState;
  users: NodeUse[];
  open: boolean;
  onEnter(): void;
  onLeave(): void;
  onClick(): void;
}

function Hotspot({ part, ring, users, open, onEnter, onLeave, onClick }: HotspotProps) {
  const name = (ONBOARD_BUTTONS[part.ref] ? `${part.label} button on the board` : CONNECTORS[part.ref]?.name) ?? part.label;
  const usedBy = users.length ? `, used by ${users.map((u) => u.title).join(', ')}` : '';
  const onKeyDown = (e: KeyboardEvent) => {
    if (e.key === 'Enter' || e.key === ' ') {
      e.preventDefault();
      onClick();
    }
  };
  const inset = 0.35;
  return (
    <g
      className={s.hotspot}
      data-ring={ring}
      data-open={open}
      tabIndex={0}
      role="button"
      aria-label={`${name}${usedBy}`}
      aria-expanded={open}
      onPointerEnter={onEnter}
      onPointerLeave={onLeave}
      onFocus={onEnter}
      onBlur={onLeave}
      onClick={onClick}
      onKeyDown={onKeyDown}
    >
      <rect
        className={s.ring}
        x={part.x - part.w / 2 + inset}
        y={part.y - part.h / 2 + inset}
        width={part.w - 2 * inset}
        height={part.h - 2 * inset}
        rx={0.8}
      />
    </g>
  );
}

/**
 * The card sits beside the hotspot, on the side with more room. Parts in the upper half align the card's top with
 * their top edge, parts in the lower half its bottom with their bottom edge, so the card stays over the board.
 */
function CardAnchor({ part, onEnter, onLeave, children }: { part: Part; onEnter(): void; onLeave(): void; children: ReactNode }) {
  const right = part.x < BOARD.w / 2;
  const edge = right ? part.x + part.w / 2 : part.x - part.w / 2;
  const upper = part.y < BOARD.h / 2;
  const percent = (mm: number) => `${(Math.max(0, mm) / BOARD.h) * 100}%`;
  const vertical = upper ? { top: percent(part.y - part.h / 2) } : { bottom: percent(BOARD.h - (part.y + part.h / 2)) };
  return (
    <div
      className={s.anchor}
      data-side={right ? 'right' : 'left'}
      style={{ left: `${(edge / BOARD.w) * 100}%`, ...vertical }}
      onPointerEnter={onEnter}
      onPointerLeave={onLeave}
    >
      {children}
    </div>
  );
}

/** A soft glow over the LED connector in the strip's average colour, so a lit strip shows on the board too. */
function LedGlow() {
  const pixels = useLivePixels();
  const glow = useMemo(() => averageColour(pixels), [pixels]);
  const part = PARTS.find((p) => p.ref === 'J60');
  if (!glow || !part) return null;
  return (
    <g className={s.glow} style={{ opacity: glow.strength }}>
      <defs>
        <radialGradient id="led-glow">
          <stop offset="0%" stopColor={glow.colour} stopOpacity={0.9} />
          <stop offset="100%" stopColor={glow.colour} stopOpacity={0} />
        </radialGradient>
      </defs>
      <circle cx={part.x} cy={part.y} r={part.h * 0.9} fill="url(#led-glow)" />
    </g>
  );
}

/** Average of the lit pixels and how bright they are (0..1), or null when the strip is dark. */
export function averageColour(pixels: readonly string[]): { colour: string; strength: number } | null {
  let r = 0;
  let g = 0;
  let b = 0;
  let lit = 0;
  for (const p of pixels) {
    const n = parseInt(p.slice(1), 16);
    if (!Number.isFinite(n) || n === 0) continue;
    r += (n >> 16) & 255;
    g += (n >> 8) & 255;
    b += n & 255;
    lit++;
  }
  if (lit === 0) return null;
  const avg = [r / lit, g / lit, b / lit].map(Math.round) as [number, number, number];
  const peak = Math.max(...avg);
  const scale = 255 / Math.max(peak, 1);
  const colour = `rgb(${avg.map((c) => Math.round(c * scale)).join(' ')})`;
  return { colour, strength: Math.min(1, 0.35 + (peak / 255) * (lit / pixels.length)) };
}

// ---------------------------------------------------------------------------------------------------------------------

/** Ring state per place, from configuration use, node states, safety faults and live activity. */
function useRings(usage: Map<string, NodeUse[]>): (place: string) => RingState {
  const status = useStore((st) => st.device.nodeStatus);
  const sys = useStore((st) => st.device.sys);
  const trig = useLiveValue('@btn:trig');
  const plus = useLiveValue('@btn:plus');
  const minus = useLiveValue('@btn:minus');
  const pixels = useLivePixels();
  const ledsLit = pixels.some((p) => p.slice(1) !== '000000');
  const buttons = { trig: trig === true, plus: plus === true, minus: minus === true };
  return (place) => ringState(place, { usage, status, sys, buttons, ledsLit });
}

/**
 * Which card is open: the hovered or focused place, or a pinned one. Hover closes after a short delay so the pointer
 * can travel into the card; a pinned card stays until Escape, a click on the board, or another pin.
 */
function useCardState() {
  const [hovered, setHovered] = useState<string | null>(null);
  const [pinned, setPinned] = useState<string | null>(null);
  const timer = useRef<ReturnType<typeof setTimeout> | null>(null);

  const cancel = () => {
    if (timer.current) clearTimeout(timer.current);
    timer.current = null;
  };
  const hover = (ref: string) => {
    cancel();
    setHovered(ref);
  };
  const leave = () => {
    cancel();
    timer.current = setTimeout(() => setHovered(null), HIDE_DELAY_MS);
  };
  const close = () => {
    cancel();
    setHovered(null);
    setPinned(null);
  };
  const togglePin = (ref: string) => setPinned((current) => (current === ref ? null : ref));

  useEffect(() => {
    const onKey = (e: globalThis.KeyboardEvent) => e.key === 'Escape' && close();
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener('keydown', onKey);
      cancel();
    };
  }, []);

  return { open: hovered ?? pinned, pinned, hover, leave, keepOpen: cancel, togglePin, close };
}
