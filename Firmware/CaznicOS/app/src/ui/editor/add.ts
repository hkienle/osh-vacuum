/**
 * Adding modules from the palette, the add menu or a dropped wire: one place that turns "this type, here" into a
 * `graph.add_node` call with a free canvas position.
 */
import { useReactFlow } from '@xyflow/react';
import { act } from '../../api';
import { getState } from '../../state/store';
import type { CatalogIndex } from '../../model/catalog';
import type { NodeTypeDescriptor, ParamValue, PortType } from '../../protocol/messages';
import { typesCompatible, visiblePorts } from '../../model/ports';
import { CATEGORY_LABEL, NODE_WIDTH, NODE_WIDTH_WIDE } from './graph-view';
import { inlineParams, inputItems } from './NodeView';

export const DRAG_TYPE = 'application/x-caznic-type';

/** Grid of the spots tried around the wanted one, and the room kept between modules. */
const STEP = 16;
const GAP = 24;
/** How far (in steps) the search for a free spot reaches around the wanted one. */
const REACH = 48;
/** A module's parts as drawn (NodeView, editor.module.css): title bar, the rows' padding, a row, an inline field. */
const SIZE = { header: 32, rows: 8, row: 24, inline: 30, inlinePad: 14 } as const;
/** A module React Flow has not measured yet. */
const UNMEASURED_H = 120;
/** The canvas toolbars along the top of the canvas (screen pixels): a new module does not land under them. */
const TOOLBARS_H = 56;

export interface AddOptions {
  /** Screen point for the module's top-left corner; default: the centre of the canvas. */
  client?: { x: number; y: number } | undefined;
  params?: Record<string, ParamValue>;
  linkFrom?: string | undefined;
  linkTo?: string | undefined;
}

/** A module's place on the canvas, in canvas coordinates. */
export interface Box {
  x: number;
  y: number;
  w: number;
  h: number;
}

/** The canvas element's centre on screen (there is one canvas). */
function canvasCentre(): { x: number; y: number } {
  const rect = document.querySelector('[data-canvas]')?.getBoundingClientRect();
  return rect ? { x: rect.left + rect.width / 2 - NODE_WIDTH / 2, y: rect.top + rect.height / 2 - 40 } : { x: 400, y: 300 };
}

/** The size a new module of this type takes, from its ports and inline fields, before React Flow has measured it. */
export function estimateSize(descriptor: NodeTypeDescriptor, catalog: CatalogIndex, expert: boolean, params: Record<string, ParamValue> = {}): { w: number; h: number } {
  const values = catalog.effectiveParams({ type: descriptor.type, params });
  const none = new Set<string>();
  const items = inputItems(visiblePorts(descriptor.inputs, none, expert, values), none);
  const rows = items.reduce((n, item) => n + (item.kind === 'group' ? item.slots.length : 1), 0);
  const outputs = visiblePorts(descriptor.outputs, none, expert, values).length;
  const inline = inlineParams(descriptor, none, values).length;
  const h = SIZE.header + SIZE.rows + Math.max(rows, outputs) * SIZE.row + (inline ? inline * SIZE.inline + SIZE.inlinePad : 0);
  return { w: descriptor.wide ? NODE_WIDTH_WIDE : NODE_WIDTH, h };
}

/** The part of the canvas on screen, in canvas coordinates, below the toolbars along its top. */
function visibleCanvas(toFlow: (p: { x: number; y: number }) => { x: number; y: number }): Box | undefined {
  const rect = document.querySelector('[data-canvas]')?.getBoundingClientRect();
  if (!rect) return undefined;
  const a = toFlow({ x: rect.left, y: rect.top + TOOLBARS_H });
  const b = toFlow({ x: rect.right, y: rect.bottom });
  return { x: a.x, y: a.y, w: b.x - a.x, h: b.y - a.y };
}

function overlaps(a: Box, b: Box): boolean {
  return a.x < b.x + b.w + GAP && b.x < a.x + a.w + GAP && a.y < b.y + b.h + GAP && b.y < a.y + a.h + GAP;
}

function inside(a: Box, view: Box): boolean {
  return a.x >= view.x && a.y >= view.y && a.x + a.w <= view.x + view.w && a.y + a.h <= view.y + view.h;
}

/**
 * The spot nearest to `at` where a module of `size` keeps clear of every module in `boxes`: the nearest one that is
 * also in view when there is one (so the new module is seen), else the nearest one at all, else `at` itself.
 */
export function freeSpot(at: { x: number; y: number }, size: { w: number; h: number }, boxes: readonly Box[], view?: Box): { x: number; y: number } {
  const start = { x: Math.round(at.x), y: Math.round(at.y) };
  const spots: { x: number; y: number; d: number }[] = [];
  for (let i = -REACH; i <= REACH; i++) {
    for (let j = -REACH; j <= REACH; j++) spots.push({ x: start.x + i * STEP, y: start.y + j * STEP, d: Math.hypot(i, j) });
  }
  spots.sort((a, b) => a.d - b.d);
  let fallback: { x: number; y: number } | null = null;
  for (const spot of spots) {
    const box = { x: spot.x, y: spot.y, w: size.w, h: size.h };
    if (boxes.some((b) => overlaps(box, b))) continue;
    if (!view || inside(box, view)) return { x: spot.x, y: spot.y };
    fallback ??= { x: spot.x, y: spot.y };
  }
  return fallback ?? start;
}

export function useAddModule() {
  const flow = useReactFlow();
  return (type: string, options: AddOptions = {}) => {
    const { catalog, ui } = getState();
    const descriptor = catalog.index.get(type);
    const size = descriptor ? estimateSize(descriptor, catalog.index, ui.mode === 'expert', options.params) : { w: NODE_WIDTH, h: UNMEASURED_H };
    // React Flow's measured sizes where it has them: inline fields and badges on a second line make a module taller.
    const boxes = flow.getNodes().map((n) => ({ x: n.position.x, y: n.position.y, w: n.measured?.width ?? NODE_WIDTH, h: n.measured?.height ?? UNMEASURED_H }));
    const view = visibleCanvas((p) => flow.screenToFlowPosition(p));
    const at = freeSpot(flow.screenToFlowPosition(options.client ?? canvasCentre()), size, boxes, view);
    return act('graph.add_node', {
      type,
      ...at,
      ...(options.params ? { params: options.params } : {}),
      ...(options.linkFrom ? { link_from: options.linkFrom } : {}),
      ...(options.linkTo ? { link_to: options.linkTo } : {}),
    });
  };
}

/** A pending connection that a new module should complete: the dragged port's type and side. */
export interface PortFilter {
  type: PortType;
  /** 'source': dragged from an output, the new module needs a fitting input. */
  side: 'source' | 'target';
}

/** Whether a type has a port that completes the pending connection. */
export function fitsFilter(descriptor: NodeTypeDescriptor, filter: PortFilter | null): boolean {
  if (!filter) return true;
  return filter.side === 'source'
    ? descriptor.inputs.some((p) => typesCompatible(filter.type, p.type))
    : descriptor.outputs.some((p) => typesCompatible(p.type, filter.type));
}

/** A search word matches from its start ("wenn" for "we"), or anywhere once the query has three letters. */
function matchesWord(word: string, q: string): boolean {
  return word.startsWith(q) || (q.length >= 3 && word.includes(q));
}

/**
 * Types matching a search, by name first, then type id and search words, then summary and category. Expert-only types
 * need Expert.
 */
export function searchTypes(catalog: CatalogIndex, query: string, expert: boolean, filter: PortFilter | null = null): NodeTypeDescriptor[] {
  const q = query.trim().toLowerCase();
  const score = (d: NodeTypeDescriptor): number => {
    if (!q) return 1;
    if (d.name.toLowerCase().startsWith(q)) return 4;
    if (d.name.toLowerCase().includes(q)) return 3;
    if (d.type.toLowerCase().includes(q)) return 2;
    if ((d.search ?? []).some((word) => matchesWord(word.toLowerCase(), q))) return 2;
    return `${d.summary} ${CATEGORY_LABEL[d.category]}`.toLowerCase().includes(q) ? 1 : 0;
  };
  return catalog.descriptors
    .filter((d) => (expert || !d.expert) && fitsFilter(d, filter))
    .map((d) => ({ d, score: score(d) }))
    .filter((e) => e.score > 0)
    .sort((a, b) => b.score - a.score)
    .map((e) => e.d);
}
