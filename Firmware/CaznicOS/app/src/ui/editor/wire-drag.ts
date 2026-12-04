/**
 * Dragging wires (proposal §9.1): which ports a dragged wire may end on, what a released wire does, picking a wire up
 * from its input, and Escape. Shared by the canvas (new wires, grabbed wire ends) and the module view (picking up).
 *
 * A released wire: on a fitting port it connects (on a collecting input whose port is taken, to the next free input of
 * the group); on a port it would close a loop through, it connects through a new Previous value; on a module's body,
 * to the first free fitting port; on empty canvas, a new wire opens the add menu and a picked-up wire is removed.
 * Every outcome is one command, so one undo step.
 */
import { XYHandle, type FinalConnectionState } from '@xyflow/system';
import type { useReactFlowStoreApi } from '@xyflow/react';
import { act } from '../../api';
import { getState } from '../../state/store';
import { formatPortRef, parsePortRef, typesCompatible, type PortRef } from '../../model/ports';
import { bodyDropPort, landingInput, previousFits, wouldLoop } from '../../model/wiring';
import type { ConfigDoc, PortType } from '../../protocol/messages';
import { inputDesc, outputDesc, wireId } from './graph-view';
import { setEditor } from './editor-state';
import type { AddMenuRequest } from './AddMenu';

type StoreApi = ReturnType<typeof useReactFlowStoreApi>;

/** A link as the document holds it: "node.port" of the output and of the input. */
export interface Link {
  from: string;
  to: string;
}

type Side = 'source' | 'target';
type Point = { x: number; y: number };

/** The link whose wire is being moved: checks ignore it, so it can land where it was or close the same path again. */
let lifted: Link | null = null;
/** Set while Escape ends a drag: the release does nothing. */
let cancelled = false;

export const portRef = (node: string, handle: string | null | undefined): string => `${node}.${handle ?? ''}`;

/** The working document as a drag sees it: without the link being moved. */
export function dragDoc(): ConfigDoc {
  const { doc } = getState().graph;
  const moving = lifted;
  return moving ? { ...doc, links: doc.links.filter(([f, t]) => !(f === moving.from && t === moving.to)) } : doc;
}

export function setLifted(link: Link | null): void {
  lifted = link;
  setEditor({ lifted: link ? wireId(link.from, link.to) : null });
}

export type Verdict = { ok: true } | { ok: false; reason: 'unknown' | 'type' | 'loop' };

/** Whether a wire from output `from` into input `to` may be made; a loop or a type that does not fit is refused. */
export function judge(from: PortRef, to: PortRef): Verdict {
  const doc = dragDoc();
  const catalog = getState().catalog.index;
  const out = outputDesc(doc, catalog, formatPortRef(from));
  const inp = inputDesc(doc, catalog, formatPortRef(to));
  if (!out || !inp) return { ok: false, reason: 'unknown' };
  if (!typesCompatible(out.type, inp.type)) return { ok: false, reason: 'type' };
  if (wouldLoop(doc, catalog, from, to)) return { ok: false, reason: 'loop' };
  return { ok: true };
}

/** A refused loop can still be made through a Previous value when the types allow it. */
export function canBreakLoop(from: PortRef, to: PortRef): boolean {
  const doc = dragDoc();
  const catalog = getState().catalog.index;
  const out = outputDesc(doc, catalog, formatPortRef(from));
  const inp = inputDesc(doc, catalog, formatPortRef(to));
  return Boolean(out && inp && catalog.get('previous') && previousFits(out.type, inp.type));
}

/** The ends of a connection or wire: `source`/`target` node ids and their handle ids. */
type Ends = { source: string; target: string; sourceHandle?: string | null | undefined; targetHandle?: string | null | undefined };

export function connectionEnds(c: Ends): { from: PortRef; to: PortRef } {
  return { from: { node: c.source, port: c.sourceHandle ?? '' }, to: { node: c.target, port: c.targetHandle ?? '' } };
}

/** React Flow's check while a wire is dragged and on click-to-connect. */
export function isValidConnection(c: Ends): boolean {
  const { from, to } = connectionEnds(c);
  return judge(from, to).ok;
}

/** Where a wire landing on input `to` ends up (the next free input of a collecting input). */
export function landing(to: PortRef): PortRef {
  return landingInput(dragDoc(), getState().catalog.index, to);
}

/** Connects (or, for a picked-up wire, moves) a wire whose ends fit. */
export function completeWire(from: PortRef, to: PortRef, lift: Link | null, viaPrevious = false): void {
  if (cancelled) return;
  const target = landing(to);
  const a = formatPortRef(from);
  const b = formatPortRef(target);
  const loop = viaPrevious ? { insert_previous: true } : {};
  if (lift) {
    if (lift.from === a && lift.to === b) return; // put back where it was
    void act('graph.reconnect', { old_from: lift.from, old_to: lift.to, from: a, to: b, ...loop });
  } else {
    void act('graph.connect', { from: a, to: b, ...loop });
  }
}

function clientPoint(event: MouseEvent | TouchEvent): Point {
  const p = 'changedTouches' in event ? event.changedTouches[0]! : event;
  return { x: p.clientX, y: p.clientY };
}

/** The module under a screen point, if any. */
export function moduleAt(point: Point): string | null {
  const el = document.elementFromPoint(point.x, point.y)?.closest('.react-flow__node');
  return el?.getAttribute('data-id') ?? null;
}

/** The port a wire released over a module's body goes to (see `bodyDropPort`). */
export function bodyTarget(nodeId: string, fixed: PortRef, side: Side, type: PortType): PortRef | null {
  const { ui, catalog } = getState();
  return bodyDropPort(dragDoc(), catalog.index, nodeId, { type, side, node: fixed.node }, ui.mode === 'expert');
}

export interface DropContext {
  /** Opens the add menu for a new wire released on empty canvas. */
  openMenu(request: AddMenuRequest): void;
}

/**
 * The end of a drag. A wire released on a fitting port was already connected (React Flow calls `onConnect` first);
 * this handles the rest: a refused loop, a module's body, empty canvas.
 */
export function dropWire(event: MouseEvent | TouchEvent, state: FinalConnectionState, lift: Link | null, ctx: DropContext | null): void {
  try {
    if (!cancelled && !state.isValid) release(event, state, lift, ctx);
  } finally {
    setLifted(null);
    setEditor({ insertInto: null });
  }
}

function release(event: MouseEvent | TouchEvent, state: FinalConnectionState, lift: Link | null, ctx: DropContext | null): void {
  if (!state.fromHandle || !state.fromNode) return;
  const side: Side = state.fromHandle.type;
  const fixed = { node: state.fromNode.id, port: state.fromHandle.id ?? '' };
  const fixedRef = formatPortRef(fixed);
  const doc = getState().graph.doc;
  const catalog = getState().catalog.index;
  const type = (side === 'source' ? outputDesc(doc, catalog, fixedRef) : inputDesc(doc, catalog, fixedRef))?.type;
  if (!type) return;
  const point = clientPoint(event);
  const join = (other: PortRef) => {
    const ends = side === 'source' ? { from: fixed, to: other } : { from: other, to: fixed };
    const verdict = judge(ends.from, ends.to);
    if (verdict.ok) completeWire(ends.from, ends.to, lift);
    else if (verdict.reason === 'loop' && canBreakLoop(ends.from, ends.to)) completeWire(ends.from, ends.to, lift, true);
  };

  // Over a port that refused the wire: a loop goes through a new Previous value; a type that does not fit does nothing.
  if (state.toHandle) {
    if (state.toHandle.type !== side) join({ node: state.toHandle.nodeId, port: state.toHandle.id ?? '' });
    return;
  }
  // Over a module's body: its first free port that fits.
  const module = moduleAt(point);
  if (module) {
    const other = bodyTarget(module, fixed, side, type);
    if (other) join(other);
    return;
  }
  // Anywhere else: a picked-up wire (or a grabbed wire end) is removed; a new wire opens the add menu on empty canvas.
  if (lift) {
    void act('graph.disconnect', { to: lift.to, from: lift.from });
    return;
  }
  const onPane = document.elementFromPoint(point.x, point.y)?.closest('.react-flow__pane');
  if (onPane && ctx) ctx.openMenu({ client: point, pending: { port: fixedRef, filter: { type, side } } });
}

/**
 * Starts dragging the wire that ends at a connected input: its input end follows the pointer from the output it comes
 * from, as if its end had been grabbed. Called on mouse down or touch start on the input.
 */
export function pickUpWire(event: MouseEvent | TouchEvent, api: StoreApi, link: Link): void {
  const from = parsePortRef(link.from);
  if (!from) return;
  const o = api.optionsStore.getState();
  const handleDomNode = document.querySelector(`.react-flow__handle[data-id="${o.rfId}-${from.node}-${from.port}-source"]`);
  if (!handleDomNode) return;
  XYHandle.onPointerDown(event, {
    autoPanOnConnect: o.autoPanOnConnect,
    connectionMode: o.connectionMode,
    connectionRadius: o.connectionRadius,
    domNode: o.domNode,
    nodeLookup: api.nodesStore.getState().nodeLookup,
    lib: 'react',
    isTarget: false,
    handleId: from.port,
    nodeId: from.node,
    edgeUpdaterType: 'source',
    flowId: o.rfId,
    panBy: o.panBy,
    cancelConnection: o.cancelConnection,
    onConnectStart: () => setLifted(link),
    onConnect: (c) => {
      const ends = connectionEnds(c);
      completeWire(ends.from, ends.to, link);
    },
    onConnectEnd: (e, state) => dropWire(e, state, link, null),
    updateConnection: o.updateConnection,
    isValidConnection: (c) => isValidConnection(c),
    getTransform: () => api.viewportStore.getState().transform,
    getFromHandle: () => api.connectionStore.getState().connection.fromHandle,
    autoPanSpeed: o.autoPanSpeed,
    dragThreshold: o.connectionDragThreshold,
    handleDomNode,
  });
}

/** Escape while a wire is dragged: the drag ends where it is and nothing changes. Returns whether a drag was ended. */
export function cancelWireDrag(api: StoreApi): boolean {
  if (!api.connectionStore.getState().connection.inProgress) return false;
  cancelled = true;
  try {
    // React Flow ends a drag on the next mouseup or touchend anywhere in the document.
    document.dispatchEvent(new MouseEvent('mouseup', { bubbles: true, cancelable: true }));
  } finally {
    cancelled = false;
    setLifted(null);
    api.optionsStore.getState().cancelConnection();
  }
  return true;
}
