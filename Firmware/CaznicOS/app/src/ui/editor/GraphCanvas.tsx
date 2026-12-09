/**
 * The node canvas (PLAN §9.6): React Flow showing the working graph, the toolbar, the add menu, the context menu, the
 * hint beside a dragged wire and the empty state. Behaviour lives in canvas-hooks.ts and wire-drag.ts; this file
 * assembles it.
 */
import { useCallback, useRef, type DragEvent, type MouseEvent as ReactMouseEvent } from 'react';
import { Background, BackgroundVariant, MiniMap, Panel, ReactFlow, useReactFlow, useViewport } from '@xyflow/react';
import { LayoutGrid, Maximize, Minus, Plus, Redo2, Undo2 } from 'lucide-react';
import s from './editor.module.css';
import { act } from '../../api';
import { getState, useStore } from '../../state/store';
import { rememberView, viewOf } from '../../state/workspace';
import { useExpert } from '../hooks';
import { Button, IconButton } from '../components';
import { MOD } from '../shell/shortcuts';
import { NodeView } from './NodeView';
import { ConnectionLine, WireEdge } from './WireEdge';
import { AddMenu, type AddMenuRequest } from './AddMenu';
import { DRAG_TYPE, useAddModule } from './add';
import { useCanvasKeys, useCanvasPointer, useDeletion, useFlowEdges, useFlowNodes, useFocusNode, useNarrow, useNodeEvents, useWiring } from './canvas-hooks';
import { MINIMAP, fitNow, initialFitOptions, minimapShown } from './graph-view';
import { ContextMenu } from './ContextMenu';
import { DragHint } from './DragHint';
import { setEditor, useEditor } from './editor-state';

const NODE_TYPES = { module: NodeView };
const EDGE_TYPES = { wire: WireEdge };
const SNAP_GRID: [number, number] = [8, 8];
const ZOOM = { min: 0.25, max: 2 };
const ICON = { size: 16, strokeWidth: 1.5 };

export function GraphCanvas() {
  const configId = useStore((st) => st.graph.doc.id);
  const expert = useExpert();
  const narrow = useNarrow();
  const minimap = minimapShown(expert, narrow);
  const menu = useEditor((st) => st.addMenu);
  const pointer = useRef<{ x: number; y: number } | null>(null);
  const wrapper = useRef<HTMLDivElement>(null);

  const centre = useCallback(() => {
    const rect = wrapper.current?.getBoundingClientRect();
    return rect ? { x: rect.left + rect.width / 2 - 140, y: rect.top + rect.height / 3 } : { x: 400, y: 300 };
  }, []);
  const setMenu = useCallback((request: AddMenuRequest | null) => setEditor({ addMenu: request, menu: null }), []);
  const openMenuAt = useCallback((client: { x: number; y: number }) => setMenu({ client }), [setMenu]);
  const closeMenu = useCallback(() => setMenu(null), [setMenu]);

  const { nodes, onNodesChange } = useFlowNodes();
  const { edges, onEdgesChange } = useFlowEdges();
  const nodeEvents = useNodeEvents();
  const wiring = useWiring(setMenu);
  const onBeforeDelete = useDeletion();
  const drop = usePaletteDrop();
  const pointerEvents = useCanvasPointer();
  useCanvasKeys(openMenuAt, pointer, centre);
  useFocusNode();

  const saved = viewOf(configId);
  const onDoubleClick = (e: ReactMouseEvent) => {
    if ((e.target as Element).classList.contains('react-flow__pane')) openMenuAt({ x: e.clientX, y: e.clientY });
  };

  return (
    <div
      ref={wrapper}
      className={s.canvas}
      data-canvas
      onPointerMove={(e) => (pointer.current = { x: e.clientX, y: e.clientY })}
      onPointerLeave={() => (pointer.current = null)}
      onDoubleClick={onDoubleClick}
      onDragOver={drop.onDragOver}
      onDrop={drop.onDrop}
      {...pointerEvents}
    >
      <ReactFlow
        nodes={nodes}
        edges={edges}
        nodeTypes={NODE_TYPES}
        edgeTypes={EDGE_TYPES}
        onNodesChange={onNodesChange}
        onEdgesChange={onEdgesChange}
        {...nodeEvents}
        {...wiring}
        onBeforeDelete={onBeforeDelete}
        onMoveEnd={(_e, viewport) => rememberView(configId, viewport)}
        connectionLineComponent={ConnectionLine}
        defaultViewport={saved}
        fitView={!saved}
        fitViewOptions={initialFitOptions(minimap, narrow)}
        minZoom={ZOOM.min}
        maxZoom={ZOOM.max}
        snapToGrid
        snapGrid={SNAP_GRID}
        selectionOnDrag
        panOnDrag={[1, 2]}
        // Two fingers on a trackpad move the canvas in every direction, a pinch zooms (as in Figma); a mouse wheel
        // scrolls up and down, with Cmd (Ctrl) it zooms.
        panOnScroll
        multiSelectionKeyCode="Shift"
        deleteKeyCode={['Delete', 'Backspace']}
        zoomOnDoubleClick={false}
        edgesReconnectable
        elevateNodesOnSelect
        proOptions={{ hideAttribution: true }}
      >
        <Background variant={BackgroundVariant.Dots} gap={16} size={1} />
        <CanvasToolbar onAdd={(e) => openMenuAt(belowButton(e))} />
        <ZoomControls />
        {minimap && <MiniMap position="bottom-right" pannable zoomable ariaLabel="Overview" style={{ width: MINIMAP.width, height: MINIMAP.height, margin: MINIMAP.margin }} />}
        <DragHint />
      </ReactFlow>
      {nodes.length === 0 && <EmptyCanvas onAdd={() => openMenuAt(centre())} />}
      {menu && <AddMenu request={menu} onClose={closeMenu} />}
      <ContextMenu />
    </div>
  );
}

function belowButton(e: ReactMouseEvent<HTMLButtonElement>): { x: number; y: number } {
  const rect = e.currentTarget.getBoundingClientRect();
  return { x: rect.left, y: rect.bottom + 4 };
}

/** Palette entries dropped onto the canvas become modules where they land. */
function usePaletteDrop() {
  const add = useAddModule();
  const onDragOver = (e: DragEvent) => {
    if (!e.dataTransfer.types.includes(DRAG_TYPE)) return;
    e.preventDefault();
    e.dataTransfer.dropEffect = 'copy';
  };
  const onDrop = (e: DragEvent) => {
    const raw = e.dataTransfer.getData(DRAG_TYPE);
    if (!raw) return;
    e.preventDefault();
    const { type, params } = JSON.parse(raw) as { type: string; params?: Record<string, string> };
    void add(type, { client: { x: e.clientX - 24, y: e.clientY - 16 }, ...(params ? { params } : {}) });
  };
  return { onDragOver, onDrop };
}

function CanvasToolbar({ onAdd }: { onAdd(e: ReactMouseEvent<HTMLButtonElement>): void }) {
  const canUndo = useStore((st) => st.graph.canUndo);
  const canRedo = useStore((st) => st.graph.canRedo);
  const empty = useStore((st) => st.graph.doc.nodes.length === 0);
  const flow = useReactFlow();
  const tidy = async () => {
    await act('graph.layout', {});
    requestAnimationFrame(() => void flow.fitView({ ...fitNow(getState().ui.mode === 'expert'), duration: 300 }));
  };
  return (
    <Panel position="top-left" className={s.toolbar}>
      <IconButton label="Add a module" shortcut="A" icon={<Plus {...ICON} />} onClick={onAdd} />
      <span className={s.toolbarRule} />
      <IconButton label="Undo" shortcut={`${MOD}Z`} icon={<Undo2 {...ICON} />} disabled={!canUndo} onClick={() => void act('graph.undo', {})} />
      <IconButton label="Redo" shortcut={`⇧${MOD}Z`} icon={<Redo2 {...ICON} />} disabled={!canRedo} onClick={() => void act('graph.redo', {})} />
      <span className={s.toolbarRule} />
      <IconButton label="Tidy: arrange left to right" icon={<LayoutGrid {...ICON} />} disabled={empty} onClick={() => void tidy()} />
    </Panel>
  );
}

function ZoomControls() {
  const { zoom } = useViewport();
  const flow = useReactFlow();
  return (
    <Panel position="top-right" className={s.toolbar}>
      <IconButton label="Zoom out" icon={<Minus {...ICON} />} onClick={() => void flow.zoomOut({ duration: 150 })} />
      <span className={s.zoom} aria-label="Zoom">
        {Math.round(zoom * 100)} %
      </span>
      <IconButton label="Zoom in" icon={<Plus {...ICON} />} onClick={() => void flow.zoomIn({ duration: 150 })} />
      <span className={s.toolbarRule} />
      <IconButton label="Show everything" shortcut="Home" icon={<Maximize {...ICON} />} onClick={() => void flow.fitView(fitNow(getState().ui.mode === 'expert'))} />
    </Panel>
  );
}

function EmptyCanvas({ onAdd }: { onAdd(): void }) {
  return (
    <div className={s.canvasEmpty}>
      <span>Add a module</span>
      <Button variant="primary" onClick={onAdd} aria-label="Add a module">
        <Plus {...ICON} />
      </Button>
      <span className="label">or drag one from the left</span>
    </div>
  );
}
