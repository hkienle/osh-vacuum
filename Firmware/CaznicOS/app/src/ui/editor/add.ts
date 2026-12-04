/**
 * Adding modules from the palette, the add menu or a dropped wire: one place that turns "this type, here" into a
 * `graph.add_node` call with a free canvas position.
 */
import { useReactFlow } from '@xyflow/react';
import { act } from '../../api';
import { getState } from '../../state/store';
import type { CatalogIndex } from '../../model/catalog';
import type { NodeTypeDescriptor, ParamValue, PortType } from '../../protocol/messages';
import { typesCompatible } from '../../model/ports';
import { CATEGORY_LABEL, NODE_WIDTH } from './graph-view';

export const DRAG_TYPE = 'application/x-caznic-type';

const STEP = 32;

export interface AddOptions {
  /** Screen point for the module's top-left corner; default: the centre of the canvas. */
  client?: { x: number; y: number } | undefined;
  params?: Record<string, ParamValue>;
  linkFrom?: string | undefined;
  linkTo?: string | undefined;
}

/** The canvas element's centre on screen (there is one canvas). */
function canvasCentre(): { x: number; y: number } {
  const rect = document.querySelector('[data-canvas]')?.getBoundingClientRect();
  return rect ? { x: rect.left + rect.width / 2 - NODE_WIDTH / 2, y: rect.top + rect.height / 2 - 40 } : { x: 400, y: 300 };
}

/** Moves a spot down-right until no module starts there, so repeated clicks do not stack modules. */
export function freeSpot(at: { x: number; y: number }): { x: number; y: number } {
  const nodes = getState().graph.doc.nodes;
  const taken = (p: { x: number; y: number }) => nodes.some((n) => n.ui && Math.abs(n.ui.x - p.x) < STEP && Math.abs(n.ui.y - p.y) < STEP);
  let spot = { x: Math.round(at.x), y: Math.round(at.y) };
  for (let i = 0; i < 20 && taken(spot); i++) spot = { x: spot.x + STEP, y: spot.y + STEP };
  return spot;
}

export function useAddModule() {
  const flow = useReactFlow();
  return (type: string, options: AddOptions = {}) => {
    const at = freeSpot(flow.screenToFlowPosition(options.client ?? canvasCentre()));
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
