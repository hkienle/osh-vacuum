/**
 * The canvas's behaviour, one hook per concern: mirroring the document into React Flow's node and edge lists, wiring
 * (connect, move a wire end, drop a wire on a module or empty canvas: see wire-drag.ts), putting a dragged module into a
 * wire, deletion, the context menu (right-click, long-press, menu key), keyboard and clipboard, and centring on a module.
 * Every change to the configuration goes through an App API command; React Flow only holds view state.
 */
import { useCallback, useEffect, useMemo, useRef, useState, type PointerEvent as ReactPointerEvent, type RefObject } from 'react';
import {
  useNodesInitialized,
  useReactFlow,
  useReactFlowStoreApi,
  type Connection,
  type EdgeChangeset,
  type FinalConnectionState,
  type HandleType,
  type NodeChangeset,
} from '@xyflow/react';
import { act } from '../../api';
import { getState, patch, useStore } from '../../state/store';
import { insertNodeInto } from '../../model/graph';
import type { ConfigNode } from '../../protocol/messages';
import { parsePortRef } from '../../model/ports';
import { isTyping } from '../shell/shortcuts';
import { copiedFragment, copyFragment, parseFragment } from './clipboard';
import { NARROW_QUERY, fitNow, narrowScreen, wiresOf, NODE_WIDTH, type Wire } from './graph-view';
import type { ModuleNode } from './NodeView';
import type { AddMenuRequest } from './AddMenu';
import { setEditor, useEditor } from './editor-state';
import { menuTargetAt, openMenu } from './ContextMenu';
import { cancelWireDrag, completeWire, connectionEnds, dropWire, isValidConnection, portRef, setLifted, type Link } from './wire-drag';


type Point = { x: number; y: number };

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

/** Where around the pointer a wire counts as under it: a wire's own hit area is 16 px wide, this widens it to 36. */
const INSERT_REACH = [
  [0, 0],
  [0, -10],
  [0, 10],
  [-10, 0],
  [10, 0],
] as const;

/**
 * The wire under the pointer that a dragged module can go into (it has a free input and an output that fit). Wires a
 * module does not fit into are passed over, so one it fits into below them still counts.
 */
function insertableWire(point: Point, nodeId: string): string | null {
  const seen = new Set<string>();
  for (const [dx, dy] of INSERT_REACH) {
    for (const el of document.elementsFromPoint(point.x + dx, point.y + dy)) {
      const id = el.closest('.react-flow__edge')?.getAttribute('data-id');
      if (!id?.includes('>') || seen.has(id)) continue;
      seen.add(id);
      const [from, to] = id.split('>') as [string, string];
      const a = parsePortRef(from);
      const b = parsePortRef(to);
      if (!a || !b || a.node === nodeId || b.node === nodeId) continue;
      try {
        insertNodeInto(getState().graph.doc, getState().catalog.index, { node: nodeId, from: a, to: b });
        return id;
      } catch {
        // does not fit into this wire
      }
    }
  }
  return null;
}

/**
 * Commits dragged positions and mirrors React Flow's selection into the store (commands only when it differs). A single
 * module dragged over a wire it fits into highlights the wire; released there, it goes into the wire (one step).
 */
export function useNodeEvents() {
  const onNodeDrag = useCallback((event: MouseEvent | TouchEvent, node: ModuleNode, dragged: ModuleNode[]) => {
    const id = dragged.length === 1 ? insertableWire(clientPoint(event), node.id) : null;
    if (useEditor.getState().insertInto !== id) setEditor({ insertInto: id });
  }, []);
  const onNodeDragStop = useCallback((_e: unknown, _node: ModuleNode, dragged: ModuleNode[]) => {
    const positions = Object.fromEntries(dragged.map((n) => [n.id, { x: Math.round(n.position.x), y: Math.round(n.position.y) }]));
    const into = useEditor.getState().insertInto;
    setEditor({ insertInto: null });
    if (into && dragged.length === 1) {
      const [from, to] = into.split('>') as [string, string];
      const { x, y } = positions[dragged[0]!.id]!;
      void act('graph.insert_node', { node: dragged[0]!.id, from, to, x, y });
      return;
    }
    void act('graph.move_nodes', { positions });
  }, []);
  const onSelectionChange = useCallback(({ nodes }: { nodes: ModuleNode[] }) => {
    const ids = nodes.map((n) => n.id);
    const current = getState().graph.selection;
    if (ids.length === current.length && ids.every((id) => current.includes(id))) return;
    void act('ui.select', { nodes: ids });
  }, []);
  return { onNodeDrag, onNodeDragStop, onSelectionChange };
}

// ---------------------------------------------------------------------------------------------------------------------
// Wiring

function clientPoint(event: MouseEvent | TouchEvent): Point {
  const p = 'changedTouches' in event ? event.changedTouches[0]! : event;
  return { x: p.clientX, y: p.clientY };
}

const linkOf = (wire: Wire): Link => ({ from: portRef(wire.source, wire.sourceHandle), to: portRef(wire.target, wire.targetHandle) });

/**
 * Connect, replace, move a wire end, drop a wire on a module or on empty canvas (see wire-drag.ts). A fitting port
 * connects in `onConnect` / `onReconnect`; everything else is decided when the drag ends.
 */
export function useWiring(openAddMenu: (request: AddMenuRequest) => void) {
  // The wire whose end is being moved (grabbed at either end): onReconnectEnd handles its release, not onConnectEnd.
  const moving = useRef<Link | null>(null);

  const onConnect = useCallback((c: Connection) => {
    const { from, to } = connectionEnds(c);
    completeWire(from, to, null);
  }, []);

  const onConnectEnd = useCallback(
    (event: MouseEvent | TouchEvent, state: FinalConnectionState) => {
      if (moving.current) return;
      dropWire(event, state, null, { openMenu: openAddMenu });
    },
    [openAddMenu],
  );

  const onReconnectStart = useCallback((_e: unknown, wire: Wire) => {
    moving.current = linkOf(wire);
    setLifted(moving.current);
  }, []);
  const onReconnect = useCallback((_old: Wire, c: Connection) => {
    const { from, to } = connectionEnds(c);
    completeWire(from, to, moving.current);
  }, []);
  const onReconnectEnd = useCallback((event: MouseEvent | TouchEvent, _wire: Wire, _type: HandleType, state: FinalConnectionState) => {
    const link = moving.current;
    moving.current = null;
    dropWire(event, state, link, null);
  }, []);

  return { isValidConnection, onConnect, onConnectEnd, onReconnectStart, onReconnect, onReconnectEnd };
}

/** The editor in its phone layout (NARROW_QUERY), following the window as it is resized or turned. */
export function useNarrow(): boolean {
  const [narrow, setNarrow] = useState(narrowScreen);
  useEffect(() => {
    const query = window.matchMedia?.(NARROW_QUERY);
    if (!query) return;
    const update = () => setNarrow(query.matches);
    update();
    query.addEventListener('change', update);
    return () => query.removeEventListener('change', update);
  }, []);
  return narrow;
}

/** Snap radius for a dragged wire: 24 px, 40 px with a finger (proposal §9.1). Set per pointer, before a drag starts. */
const SNAP = { mouse: 24, touch: 40 } as const;
/** A press this long without moving opens the context menu on touch. */
const LONG_PRESS_MS = 500;
const LONG_PRESS_SLOP = 8;

/**
 * Pointer handling on the canvas wrapper: the snap radius per pointer type, and the context menu. A right-click opens
 * it (a right-drag still pans), as does a long-press with a finger; the browser's own menu never shows.
 */
export function useCanvasPointer() {
  const api = useReactFlowStoreApi();
  const right = useRef<{ x: number; y: number; target: Element | null } | null>(null);
  const press = useRef<{ x: number; y: number; timer: ReturnType<typeof setTimeout> } | null>(null);
  const lastTouch = useRef(false);

  useEffect(() => {
    const coarse = window.matchMedia?.('(pointer: coarse)').matches ?? false;
    api.optionsStore.setState({ connectionRadius: coarse ? SNAP.touch : SNAP.mouse });
  }, [api]);

  const endPress = () => {
    if (press.current) clearTimeout(press.current.timer);
    press.current = null;
  };

  const onPointerDownCapture = (e: ReactPointerEvent) => {
    const touch = e.pointerType !== 'mouse';
    lastTouch.current = touch;
    api.optionsStore.setState({ connectionRadius: touch ? SNAP.touch : SNAP.mouse });
    if (!e.isPrimary) return endPress(); // a second finger: pinch, not a long-press
    if (e.button === 2) right.current = { x: e.clientX, y: e.clientY, target: e.target as Element };
    if (touch) {
      endPress();
      const target = e.target as Element;
      const at = { x: e.clientX, y: e.clientY };
      press.current = {
        ...at,
        timer: setTimeout(() => {
          press.current = null;
          if (api.connectionStore.getState().connection.inProgress) return;
          const found = menuTargetAt(target);
          if (found) openMenu(found, at);
        }, LONG_PRESS_MS),
      };
    }
  };
  const onPointerMoveCapture = (e: ReactPointerEvent) => {
    if (press.current && Math.hypot(e.clientX - press.current.x, e.clientY - press.current.y) > LONG_PRESS_SLOP) endPress();
  };
  const onPointerUpCapture = (e: ReactPointerEvent) => {
    endPress();
    const start = right.current;
    if (e.button !== 2 || !start) return;
    right.current = null;
    if (Math.hypot(e.clientX - start.x, e.clientY - start.y) > 4) return; // dragged: that was a pan
    const found = menuTargetAt(start.target);
    if (found) openMenu(found, { x: e.clientX, y: e.clientY });
  };
  const onContextMenuCapture = (e: React.MouseEvent) => {
    e.preventDefault();
    // A right-click opens on release (above); a long-press with a finger has its own timer. Ctrl-click on a Mac:
    if (lastTouch.current || right.current || e.button === 2) return;
    const found = menuTargetAt(e.target as Element);
    if (found) openMenu(found, { x: e.clientX, y: e.clientY });
  };
  return { onPointerDownCapture, onPointerMoveCapture, onPointerUpCapture, onPointerCancelCapture: endPress, onContextMenuCapture };
}

/** Delete / Backspace: modules (with their links) and selected wires go through commands; React Flow removes nothing
 *  itself, the document change does. */
export function useDeletion() {
  return useCallback(async ({ nodes, edges }: { nodes: ModuleNode[]; edges: Wire[] }) => {
    const ids = nodes.map((n) => n.id);
    const links = edges
      .filter((e) => !ids.includes(e.source) && !ids.includes(e.target))
      .map((wire) => ({ from: portRef(wire.source, wire.sourceHandle), to: portRef(wire.target, wire.targetHandle) }));
    if (ids.length || links.length) await act('graph.remove', { nodes: ids, links });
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

/** The context menu from the keyboard (menu key, Shift+F10): for the focused module or wire, else for the canvas. */
function keyboardMenu(centre: () => Point): void {
  const focused = document.activeElement;
  const target = focused?.closest('.react-flow__node, .react-flow__edge') ? menuTargetAt(focused) : { kind: 'canvas' as const };
  const rect = focused?.closest('.react-flow__node, .react-flow__edge')?.getBoundingClientRect();
  if (target) openMenu(target, rect ? { x: rect.left + 16, y: rect.top + 16 } : centre());
}

/**
 * Editor keys (PLAN §9.6): A / Shift+A add, F frame selection, Home frame all, ⌘A select all, ⌘D duplicate, ⌘C / ⌘V
 * copy and paste, the menu key / Shift+F10 for the context menu, and Escape, which first cancels a wire being dragged.
 * Delete and undo are handled by React Flow and the global shortcuts.
 */
export function useCanvasKeys(openMenuAt: (client: Point) => void, pointer: RefObject<Point | null>, centre: () => Point) {
  const flow = useReactFlow();
  const api = useReactFlowStoreApi();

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

    // Escape cancels a dragged wire before anything else sees the key (menus, the selection).
    const onEscape = (e: KeyboardEvent) => {
      if (e.key === 'Escape' && cancelWireDrag(api)) {
        e.preventDefault();
        e.stopImmediatePropagation();
      }
    };

    const onKey = (e: KeyboardEvent) => {
      if (isTyping(e.target) || dialogOpen() || e.altKey) return;
      if (e.key === 'ContextMenu' || (e.shiftKey && e.key === 'F10')) {
        if (!document.activeElement?.closest('[data-canvas]') && document.activeElement !== document.body) return;
        e.preventDefault();
        keyboardMenu(centre);
        return;
      }
      const mod = e.metaKey || e.ctrlKey;
      const key = e.key.toLowerCase();
      const selection = getState().graph.selection;
      const fit = () => fitNow(getState().ui.mode === 'expert');
      if (!mod && key === 'a') openMenuAt(pointer.current ?? centre());
      else if (!mod && key === 'f') void flow.fitView(selection.length ? { ...fit(), maxZoom: 1.25, nodes: selection.map((id) => ({ id })) } : fit());
      else if (!mod && key === 'home') void flow.fitView(fit());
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

    window.addEventListener('keydown', onEscape, true);
    window.addEventListener('keydown', onKey);
    window.addEventListener('paste', onPaste);
    return () => {
      clearTimeout(fallback);
      window.removeEventListener('keydown', onEscape, true);
      window.removeEventListener('keydown', onKey);
      window.removeEventListener('paste', onPaste);
    };
  }, [flow, api, openMenuAt, pointer, centre, paste]);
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
