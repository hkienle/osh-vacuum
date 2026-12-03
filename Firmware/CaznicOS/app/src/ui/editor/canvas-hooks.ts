/**
 * The canvas's behaviour, one hook per concern: mirroring the document into React Flow's node and edge lists, wiring
 * (connect, reconnect, drop a wire on empty canvas), deletion, keyboard and clipboard, and centring on a module.
 * Every change to the configuration goes through an App API command; React Flow only holds view state.
 */
import { useCallback, useEffect, useMemo, useRef, useState, type RefObject } from 'react';
import { useNodesInitialized, useReactFlow, type Connection, type EdgeChangeset, type FinalConnectionState, type NodeChangeset } from '@xyflow/react';
import { act } from '../../api';
import { getState, patch, useStore } from '../../state/store';
import { typesCompatible } from '../../model/ports';
import type { ConfigNode } from '../../protocol/messages';
import { isTyping } from '../shell/shortcuts';
import { copiedFragment, copyFragment, parseFragment } from './clipboard';
import { inputDesc, outputDesc, wiresOf, NODE_WIDTH, type Wire } from './graph-view';
import type { ModuleNode } from './NodeView';
import type { AddMenuRequest } from './AddMenu';

/** Framing: pixels around the modules (React Flow 13 reads a number as px); the top leaves room for the toolbars. */
export const FIT_OPTIONS = { padding: { top: 72, right: 48, bottom: 48, left: 48 }, maxZoom: 1, duration: 200 } as const;

type Point = { x: number; y: number };

const portRef = (node: string, handle: string | null | undefined): string => `${node}.${handle ?? ''}`;

// ---------------------------------------------------------------------------------------------------------------------
// Document → React Flow

/** A flow node for a module; keeps the previous object when nothing it shows changed, and the drag position while
 *  the user is dragging it. */
function toFlowNode(node: ConfigNode, selected: boolean, prev: ModuleNode | undefined): ModuleNode {
  const position = prev?.dragging ? prev.position : { x: node.ui?.x ?? 0, y: node.ui?.y ?? 0 };
  if (prev && prev.selected === selected && prev.position.x === position.x && prev.position.y === position.y) return prev;
  return { ...(prev ?? { id: node.id, type: 'module', data: { id: node.id } }), position, selected };
}

function flowNodes(prev: readonly ModuleNode[]): ModuleNode[] {
  const { doc, selection } = getState().graph;
  const byId = new Map(prev.map((n) => [n.id, n]));
  const chosen = new Set(selection);
  return doc.nodes.map((n) => toFlowNode(n, chosen.has(n.id), byId.get(n.id)));
}

/** React Flow's node list, following the working graph and the selection. Drags and selection clicks apply locally
 *  at once; positions are committed on drag stop. */
export function useFlowNodes() {
  const docNodes = useStore((st) => st.graph.doc.nodes);
  const selection = useStore((st) => st.graph.selection);
  const [nodes, setNodes] = useState<ModuleNode[]>(() => flowNodes([]));
  useEffect(() => setNodes(flowNodes), [docNodes, selection]);
  const onNodesChange = useCallback((changes: NodeChangeset<ModuleNode>) => setNodes((prev) => changes.applyTo(prev)), []);
  return { nodes, onNodesChange };
}

function sameWire(a: Wire, b: Wire): boolean {
  return (
    a.source === b.source &&
    a.sourceHandle === b.sourceHandle &&
    a.target === b.target &&
    a.targetHandle === b.targetHandle &&
    a.data?.type === b.data?.type &&
    a.data?.fromPort === b.data?.fromPort &&
    JSON.stringify(a.data?.mismatch) === JSON.stringify(b.data?.mismatch)
  );
}

/** React Flow's edge list: one wire per link. Wire selection is view state and survives document changes. */
export function useFlowEdges() {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const wires = useMemo(() => wiresOf(doc, catalog), [doc, catalog]);
  const [edges, setEdges] = useState<Wire[]>(wires);
  useEffect(() => {
    setEdges((prev) => {
      const byId = new Map(prev.map((e) => [e.id, e]));
      return wires.map((w) => {
        const old = byId.get(w.id);
        if (!old) return w;
        return sameWire(old, w) ? old : { ...w, selected: old.selected ?? false };
      });
    });
  }, [wires]);
  const onEdgesChange = useCallback((changes: EdgeChangeset<Wire>) => setEdges((prev) => changes.applyTo(prev)), []);
  return { edges, onEdgesChange };
}

/** Commits dragged positions and mirrors React Flow's selection into the store (commands only when it differs). */
export function useNodeEvents() {
  const onNodeDragStop = useCallback((_e: unknown, _node: ModuleNode, dragged: ModuleNode[]) => {
    const positions = Object.fromEntries(dragged.map((n) => [n.id, { x: Math.round(n.position.x), y: Math.round(n.position.y) }]));
    void act('graph.move_nodes', { positions });
  }, []);
  const onSelectionChange = useCallback(({ nodes }: { nodes: ModuleNode[] }) => {
    const ids = nodes.map((n) => n.id);
    const current = getState().graph.selection;
    if (ids.length === current.length && ids.every((id) => current.includes(id))) return;
    void act('ui.select', { nodes: ids });
  }, []);
  return { onNodeDragStop, onSelectionChange };
}

// ---------------------------------------------------------------------------------------------------------------------
// Wiring

function clientPoint(event: MouseEvent | TouchEvent): Point {
  const p = 'changedTouches' in event ? event.changedTouches[0]! : event;
  return { x: p.clientX, y: p.clientY };
}

/** Connect, replace, detach; a wire dropped on empty canvas opens the add menu filtered to fitting modules. */
export function useWiring(openMenu: (request: AddMenuRequest) => void) {
  const isValidConnection = useCallback((c: Connection | Wire) => {
    if (c.source === c.target) return false;
    const { doc } = getState().graph;
    const catalog = getState().catalog.index;
    const out = outputDesc(doc, catalog, portRef(c.source, c.sourceHandle));
    const inp = inputDesc(doc, catalog, portRef(c.target, c.targetHandle));
    return Boolean(out && inp && typesCompatible(out.type, inp.type));
  }, []);

  const onConnect = useCallback((c: Connection) => {
    void act('graph.connect', { from: portRef(c.source, c.sourceHandle), to: portRef(c.target, c.targetHandle) });
  }, []);

  const onConnectEnd = useCallback(
    (event: MouseEvent | TouchEvent, state: FinalConnectionState) => {
      if (state.isValid || !state.fromNode || !state.fromHandle?.id) return;
      if (!(event.target as Element | null)?.classList.contains('react-flow__pane')) return;
      const side = state.fromHandle.type;
      const port = portRef(state.fromNode.id, state.fromHandle.id);
      const { doc } = getState().graph;
      const catalog = getState().catalog.index;
      const desc = side === 'source' ? outputDesc(doc, catalog, port) : inputDesc(doc, catalog, port);
      if (desc) openMenu({ client: clientPoint(event), pending: { port, filter: { type: desc.type, side } } });
    },
    [openMenu],
  );

  // Dragging a wire's end: onto another port moves it; into empty space removes it.
  const moved = useRef(false);
  const onReconnectStart = useCallback(() => {
    moved.current = false;
  }, []);
  const onReconnect = useCallback((old: Wire, c: Connection) => {
    moved.current = true;
    void reconnect(old, c);
  }, []);
  const onReconnectEnd = useCallback((_e: unknown, old: Wire) => {
    if (!moved.current) void act('graph.disconnect', { to: portRef(old.target, old.targetHandle), from: portRef(old.source, old.sourceHandle) });
  }, []);

  return { isValidConnection, onConnect, onConnectEnd, onReconnectStart, onReconnect, onReconnectEnd };
}

/** A link into an input replaces the previous one, so only a move to another input needs a disconnect first. */
async function reconnect(old: Wire, c: Connection): Promise<void> {
  const oldTo = portRef(old.target, old.targetHandle);
  const to = portRef(c.target, c.targetHandle);
  if (oldTo !== to) await act('graph.disconnect', { to: oldTo, from: portRef(old.source, old.sourceHandle) });
  await act('graph.connect', { from: portRef(c.source, c.sourceHandle), to });
}

/** Delete / Backspace: modules (with their links) and selected wires go through commands; React Flow removes nothing
 *  itself, the document change does. */
export function useDeletion() {
  return useCallback(async ({ nodes, edges }: { nodes: ModuleNode[]; edges: Wire[] }) => {
    const ids = nodes.map((n) => n.id);
    if (ids.length) await act('graph.remove_nodes', { nodes: ids });
    const loose = edges.filter((e) => !ids.includes(e.source) && !ids.includes(e.target));
    for (const wire of loose) await act('graph.disconnect', { to: portRef(wire.target, wire.targetHandle), from: portRef(wire.source, wire.sourceHandle) });
    return false;
  }, []);
}

// ---------------------------------------------------------------------------------------------------------------------
// Keyboard, clipboard, focus

/** How long `⌘V` waits for a `paste` event before using the in-app copy. */
const PASTE_FALLBACK_MS = 40;

function hasTextSelection(): boolean {
  return Boolean(window.getSelection()?.toString());
}

/** A modal dialog is open: its keys are not the canvas's. */
function dialogOpen(): boolean {
  return Boolean(document.querySelector('[role="dialog"][data-state="open"], [role="alertdialog"][data-state="open"]'));
}

/**
 * Editor keys (PLAN §9.6): A / Shift+A add, F frame selection, Home frame all, ⌘A select all, ⌘D duplicate, ⌘C / ⌘V
 * copy and paste. Delete and undo are handled by React Flow and the global shortcuts.
 */
export function useCanvasKeys(openMenuAt: (client: Point) => void, pointer: RefObject<Point | null>, centre: () => Point) {
  const flow = useReactFlow();

  const paste = useCallback(
    (fragment: ReturnType<typeof copiedFragment>) => {
      if (!fragment) return;
      const at = pointer.current ? flow.screenToFlowPosition(pointer.current) : undefined;
      void act('graph.paste', { fragment, ...(at ? { at: { x: Math.round(at.x), y: Math.round(at.y) } } : {}) });
    },
    [flow, pointer],
  );

  useEffect(() => {
    let fallback: ReturnType<typeof setTimeout> | undefined;

    const onKey = (e: KeyboardEvent) => {
      if (isTyping(e.target) || dialogOpen() || e.altKey) return;
      const mod = e.metaKey || e.ctrlKey;
      const key = e.key.toLowerCase();
      const selection = getState().graph.selection;
      if (!mod && key === 'a') openMenuAt(pointer.current ?? centre());
      else if (!mod && key === 'f') void flow.fitView(selection.length ? { ...FIT_OPTIONS, maxZoom: 1.25, nodes: selection.map((id) => ({ id })) } : FIT_OPTIONS);
      else if (!mod && key === 'home') void flow.fitView(FIT_OPTIONS);
      else if (mod && key === 'a') void act('ui.select', { nodes: getState().graph.doc.nodes.map((n) => n.id) });
      else if (mod && key === 'd' && selection.length) void act('graph.duplicate_nodes', { nodes: selection });
      else if (mod && key === 'c' && selection.length && !hasTextSelection()) copyFragment(getState().graph.doc, selection);
      else if (mod && key === 'v') fallback = setTimeout(() => paste(copiedFragment()), PASTE_FALLBACK_MS);
      else return;
      if (key !== 'c' && key !== 'v') e.preventDefault();
    };

    const onPaste = (e: ClipboardEvent) => {
      if (isTyping(e.target)) return;
      clearTimeout(fallback);
      const fragment = parseFragment(e.clipboardData?.getData('text/plain')) ?? copiedFragment();
      if (!fragment) return;
      e.preventDefault();
      paste(fragment);
    };

    window.addEventListener('keydown', onKey);
    window.addEventListener('paste', onPaste);
    return () => {
      clearTimeout(fallback);
      window.removeEventListener('keydown', onKey);
      window.removeEventListener('paste', onPaste);
    };
  }, [flow, openMenuAt, pointer, centre, paste]);
}

/** Centres the module that "Show in Configuration" or an AI edit asked for, once it is measured, then clears it. */
export function useFocusNode() {
  const focus = useStore((st) => st.ui.focusNode);
  const measured = useNodesInitialized();
  const flow = useReactFlow();
  useEffect(() => {
    if (!focus || !measured) return;
    const node = flow.getInternalNode(focus);
    if (node) {
      const width = node.measured.width ?? NODE_WIDTH;
      const height = node.measured.height ?? 80;
      const { x, y } = node.internals.positionAbsolute;
      void flow.setCenter(x + width / 2, y + height / 2, { zoom: Math.max(flow.getZoom(), 1), duration: 300 });
    }
    // View state consumed by the view (the one exception to "only commands write the store").
    patch('ui', { focusNode: null });
  }, [focus, measured, flow]);
}
