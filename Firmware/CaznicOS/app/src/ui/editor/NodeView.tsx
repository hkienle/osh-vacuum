/**
 * A module on the canvas (PLAN §9.6 "Node anatomy"): title bar with category glyph, label and state stripe; inputs
 * left and outputs right in rows, each output with its live value; a few inline fields below. Fixed width.
 * Everything is read from the store by node id, so the canvas only passes the id.
 */
import { memo, useEffect, useState, type CSSProperties, type KeyboardEvent, type MouseEvent as ReactMouseEvent, type ReactNode, type TouchEvent as ReactTouchEvent } from 'react';
import { Handle, Position, useConnection, useReactFlowStoreApi, type Node, type NodeProps } from '@xyflow/react';
import s from './editor.module.css';
import { getState, useStore } from '../../state/store';
import { useLiveValue } from '../../state/live';
import { findNode } from '../../model/graph';
import { isCodeBlock, isCodeLogic, nodeTitle, paramVisible, resolveParam } from '../../model/catalog';
import { typesCompatible, visiblePorts } from '../../model/ports';
import type { ConfigNode, NodeStatus, NodeTypeDescriptor, ParamDesc, ParamValue, PortDesc, PortType } from '../../protocol/messages';
import { Badge, Tooltip } from '../components';
import { ParamControl } from '../params/ParamField';
import { useExpert } from '../hooks';
import { formatPortValue } from '../format';
import { CODE_ERRORS, logicTiming } from '../strings';
import { CategoryGlyph, CustomMark } from './CategoryGlyph';
import { NODE_WIDTH, NODE_WIDTH_WIDE, connectedInputs, connectedOutputs } from './graph-view';
import { setEditor, useEditor } from './editor-state';
import { dragDoc, pickUpWire, type Link } from './wire-drag';
import { renameModule, setNodeParams } from './set-params';
import { wouldLoop } from '../../model/wiring';

export type ModuleNode = Node<{ id: string }, 'module'>;

const MAX_INLINE_FIELDS = 3;
/** Parameter types too large for a node; they are edited in the inspector. */
const INSPECTOR_ONLY = new Set(['expr', 'num_list', 'text']);
const PULSE_FLASH_MS = 150;

export const NodeView = memo(function NodeView({ id, selected }: NodeProps<ModuleNode>) {
  const node = useStore((st) => findNode(st.graph.doc, id));
  const descriptor = useStore((st) => (node ? st.catalog.index.get(node.type) : undefined));
  const links = useStore((st) => st.graph.doc.links);
  const catalog = useStore((st) => st.catalog.index);
  const status = useStore((st) => st.device.nodeStatus[id]?.state);
  const aiAt = useStore((st) => (st.ui.aiChanged?.ids.includes(id) ? st.ui.aiChanged.at : null));
  const dragFrom = useDragOrigin();
  const expert = useExpert();
  if (!node) return null;
  if (!descriptor) return <UnknownNode node={node} selected={selected} />;

  const inputs = connectedInputs(links, id);
  const outputs = connectedOutputs(links, id);
  const values = catalog.effectiveParams(node);
  const shownInputs = visiblePorts(descriptor.inputs, inputs, expert, values);
  const shownOutputs = visiblePorts(descriptor.outputs, outputs, expert, values);
  const inline = inlineParams(descriptor, inputs, values);
  // An input whose value is edited inline below needs no fallback text on its row.
  const inlined = new Set(inline.map((p) => p.id));
  const items = inputItems(shownInputs, inputs);
  const rows = Math.max(items.length, shownOutputs.length);
  const linkInto = (port: string): Link | null => {
    const to = `${id}.${port}`;
    const link = links.find(([, t]) => t === to);
    return link ? { from: link[0], to } : null;
  };
  const wiresFrom = (port: string): number => links.filter(([f]) => f === `${id}.${port}`).length;

  return (
    <div className={s.node} data-selected={selected} data-state={status ?? 'ok'} style={{ width: descriptor.wide ? NODE_WIDTH_WIDE : NODE_WIDTH }}>
      <NodeHeader node={node} descriptor={descriptor} />
      <div className={s.rows}>
        {Array.from({ length: rows }, (_, i) => {
          const item = items[i];
          const slots = item?.kind === 'group' ? item.slots.length : 1;
          return (
            <div className={s.row} key={i} style={slots > 1 ? { height: slots * ROW_HEIGHT } : undefined}>
              {item?.kind === 'group' ? (
                <GroupCell nodeId={id} item={item} linkInto={linkInto} dragFrom={dragFrom} />
              ) : (
                <InputCell nodeId={id} port={item?.port} values={values} inlined={inlined} link={item ? linkInto(item.port.id) : null} dragFrom={dragFrom} />
              )}
              <OutputCell nodeId={id} port={shownOutputs[i]} wires={shownOutputs[i] ? wiresFrom(shownOutputs[i]!.id) : 0} dragFrom={dragFrom} />
            </div>
          );
        })}
      </div>
      <InlineFields nodeId={id} params={inline} values={values} />
      <LogicTiming nodeId={id} descriptor={descriptor} />
      {/* Keyed by time: every new AI change mounts it again, so the flash runs once per change. */}
      {aiAt !== null && <span key={aiAt} className={s.aiFlash} aria-hidden />}
    </div>
  );
});

// ---------------------------------------------------------------------------------------------------------------------
// Header

function NodeHeader({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const expert = useExpert();
  const [editingHere, setEditing] = useState(false);
  // "Rename" in the context menu asks for the same editor.
  const renaming = useEditor((st) => st.renaming === node.id);
  const editing = editingHere || renaming;
  const title = nodeTitle(node, descriptor);
  const done = () => {
    setEditing(false);
    if (useEditor.getState().renaming === node.id) setEditor({ renaming: null });
  };
  return (
    <div className={s.header} onDoubleClick={() => setEditing(true)}>
      <span className={s.glyph}>
        <CategoryGlyph category={descriptor.category} />
      </span>
      {editing ? (
        <TitleEditor node={node} initial={title} onDone={done} />
      ) : (
        <span className={s.title} title="Double-click to rename">
          {title}
        </span>
      )}
      <HeaderMarks node={node} descriptor={descriptor} showId={expert && !editing} />
    </div>
  );
}

/** The id (Expert), the custom mark and the state badges, as one group that moves below the title when it must. */
function HeaderMarks({ node, descriptor, showId }: { node: ConfigNode; descriptor: NodeTypeDescriptor; showId: boolean }) {
  const badges = useNodeBadges(node, descriptor);
  const custom = isCodeBlock(descriptor);
  if (!showId && !custom && badges.length === 0) return null;
  return (
    <span className={s.headerMarks}>
      {showId && <span className={s.nodeId}>{node.id}</span>}
      {custom && <CustomMark />}
      {badges}
    </span>
  );
}

/** Code logic computes from the inputs of one tick and sets its outputs a tick later: the node says so (M23 §2.10). */
function LogicTiming({ nodeId, descriptor }: { nodeId: string; descriptor: NodeTypeDescriptor }) {
  const period = useStore((st) => st.device.nodeStatus[nodeId]?.period_ms);
  if (!isCodeLogic(descriptor)) return null;
  const ms = descriptor.driver?.code?.period_ms ?? period;
  if (!ms) return null;
  return (
    <div className={s.inline}>
      <span className={s.fallback}>{logicTiming(ms)}</span>
    </div>
  );
}

/** The title, edited in place (see `renameModule` for when the id follows it). */
function TitleEditor({ node, initial, onDone }: { node: ConfigNode; initial: string; onDone(): void }) {
  const expert = useExpert();
  const [draft, setDraft] = useState(initial);
  const commit = () => {
    const label = draft.trim();
    onDone();
    if (!label || label === initial) return;
    void renameModule(node.id, label, expert);
  };
  const onKeyDown = (e: KeyboardEvent<HTMLInputElement>) => {
    if (e.key === 'Enter') commit();
    if (e.key === 'Escape') onDone();
  };
  return (
    <input
      className={`nodrag ${s.titleInput}`}
      value={draft}
      maxLength={40}
      autoFocus
      onFocus={(e) => e.currentTarget.select()}
      onChange={(e) => setDraft(e.target.value)}
      onBlur={commit}
      onKeyDown={onKeyDown}
      aria-label="Module name"
    />
  );
}

/** The state badges of a module: held, disarmed, and its state when not ok. */
function useNodeBadges(node: ConfigNode, descriptor: NodeTypeDescriptor): ReactNode[] {
  const status = useStore((st) => st.device.nodeStatus[node.id]);
  const expert = useExpert();
  const disarmed = useStore((st) => st.graph.preview && !st.device.sys?.safety.armed);
  const drivesOutputs = descriptor.resources.some((r) => r === 'motor' || r === 'brush');
  const moves = descriptor.driver?.actuator?.moves;
  const badges: ReactNode[] = [];
  if (moves && status?.state === 'disarmed') {
    badges.push(
      <Tooltip key="held" content={`Held: the device sent the safe bytes for ${moves} and sends nothing else until the outputs may run again (arm, release STOP, close the menu).`}>
        <span>
          <Badge tone="warn">held</Badge>
        </span>
      </Tooltip>,
    );
  }
  if (drivesOutputs && disarmed) {
    badges.push(
      <Tooltip key="disarmed" content="Motor and brush stay off during a preview until outputs are armed. The values show what they would do.">
        <span>
          <Badge tone="warn">disarmed</Badge>
        </span>
      </Tooltip>,
    );
  }
  if (status && status.state !== 'ok' && status.state !== 'disarmed') {
    badges.push(
      <Tooltip key="state" content={stateText(status, expert)}>
        <span>
          <Badge tone={stateTone(status)}>{stateLabel(status)}</Badge>
        </span>
      </Tooltip>,
    );
  }
  return badges;
}

/** The badge of a state in words, the same on the module and in the inspector; a code block's own errors (trap,
 *  budget, stopped) by name. */
export function stateLabel(status: NodeStatus): string {
  const code = status.state === 'error' && status.err ? CODE_ERRORS[status.err.code] : undefined;
  return code?.label ?? STATE_LABEL[status.state];
}

export function stateTone(status: NodeStatus): 'error' | 'warn' {
  return status.state === 'missing' || status.state === 'error' ? 'error' : 'warn';
}

/**
 * What the badge's tooltip says: a code error in words, its raw message only in Expert mode. Simple mode hides the
 * address (unless it clashes with another module's), so there a module that does not answer points to its cable only.
 */
function stateText(status: NodeStatus, expert: boolean): string | undefined {
  const code = status.state === 'error' && status.err ? CODE_ERRORS[status.err.code] : undefined;
  if (code) return expert && status.err?.msg ? `${code.text} ${status.err.msg}` : code.text;
  if (status.state === 'missing' && !expert) return MISSING_SIMPLE;
  return status.err?.msg ?? STATE_TEXT[status.state];
}

const STATE_LABEL: Record<NodeStatus['state'], string> = { ok: 'ok', init: 'starting', missing: 'not found', error: 'error', overrun: 'slow', disarmed: 'held' };
const STATE_TEXT: Record<NodeStatus['state'], string> = {
  ok: 'The module runs.',
  init: 'The module is starting up.',
  missing: 'The device does not answer. Check the cable and the address.',
  error: 'The module reported an error.',
  overrun: 'The module takes longer than its poll interval.',
  disarmed: 'Held until the outputs may run again.',
};
const MISSING_SIMPLE = 'The device does not answer. Check its cable.';

// ---------------------------------------------------------------------------------------------------------------------
// Ports

type DragOrigin = { nodeId: string; portId: string; portType: PortType; side: 'source' | 'target' } | null;

const ROW_HEIGHT = 24;

/** The port a connection is being dragged from, so every handle can show whether it fits. */
function useDragOrigin(): DragOrigin {
  const key = useConnection((c) => (c.inProgress ? `${c.fromNode.id}|${c.fromHandle.id ?? ''}|${c.fromHandle.type}` : null));
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  if (!key) return null;
  const [nodeId, portId, side] = key.split('|') as [string, string, 'source' | 'target'];
  const node = findNode(doc, nodeId);
  const port = node && (side === 'source' ? catalog.output(node.type, portId) : catalog.input(node.type, portId));
  return port ? { nodeId, portId, portType: port.type, side } : null;
}

/**
 * Whether a handle can take the wire being dragged: true, false (dimmed), or 'loop' (it would close a loop; releasing
 * there puts a Previous value in). Null when nothing is dragged.
 */
function fits(origin: DragOrigin, nodeId: string, portId: string, side: 'source' | 'target', type: PortType): boolean | 'loop' | null {
  if (!origin) return null;
  if (origin.side === side) return false;
  const typeFits = side === 'target' ? typesCompatible(origin.portType, type) : typesCompatible(type, origin.portType);
  if (!typeFits) return false;
  const here = { node: nodeId, port: portId };
  const there = { node: origin.nodeId, port: origin.portId };
  const loop = side === 'target' ? wouldLoop(dragDoc(), getState().catalog.index, there, here) : wouldLoop(dragDoc(), getState().catalog.index, here, there);
  return loop ? 'loop' : true;
}

function portTitle(port: PortDesc): string {
  const range = port.range ? ` · ${port.range[0]}–${port.range[1]}` : '';
  const unit = port.unit ? ` ${port.unit}` : '';
  return `${port.name} · ${port.type}${range}${unit}${port.info ? `\n${port.info}` : ''}`;
}

/** Hovering a port lights up its wires. */
function hoverProps(ref: string, side: 'source' | 'target') {
  return {
    onPointerEnter: () => setEditor({ hoverPort: { ref, side } }),
    onPointerLeave: () => {
      if (useEditor.getState().hoverPort?.ref === ref) setEditor({ hoverPort: null });
    },
  };
}

interface InputHandleProps {
  nodeId: string;
  port: PortDesc;
  /** The wire into this input, if any: dragging the input picks it up. */
  link: Link | null;
  dragFrom: DragOrigin;
  style?: CSSProperties;
}

/** An input's port: a ring when free, filled when wired. A drag from a wired input picks up its wire. */
function InputHandle({ nodeId, port, link, dragFrom, style }: InputHandleProps) {
  const api = useReactFlowStoreApi();
  const pickUp = (e: ReactMouseEvent | ReactTouchEvent) => {
    if (!link || ('button' in e && e.button !== 0)) return;
    pickUpWire(e.nativeEvent, api, link);
  };
  return (
    <Handle
      type="target"
      position={Position.Left}
      id={port.id}
      className={s.handle}
      style={style}
      data-type={port.type}
      data-filled={Boolean(link)}
      data-fits={fits(dragFrom, nodeId, port.id, 'target', port.type) ?? undefined}
      isConnectableStart={!link}
      onMouseDown={pickUp}
      onTouchStart={pickUp}
      {...hoverProps(`${nodeId}.${port.id}`, 'target')}
    />
  );
}

interface InputCellProps {
  nodeId: string;
  port: PortDesc | undefined;
  /** The node's effective parameters. */
  values: Record<string, ParamValue>;
  /** Parameters shown as inline fields. */
  inlined: Set<string>;
  link: Link | null;
  dragFrom: DragOrigin;
}

function InputCell({ nodeId, port, values, inlined, link, dragFrom }: InputCellProps) {
  if (!port) return <span />;
  const fallback = link || (port.param && inlined.has(port.param)) ? null : defaultText(port, values);
  return (
    <span className={s.inCell} title={portTitle(port)}>
      <InputHandle nodeId={nodeId} port={port} link={link} dragFrom={dragFrom} />
      <span className={s.portName}>{port.name}</span>
      {fallback !== null && <span className={s.fallback}>{fallback}</span>}
    </span>
  );
}

/** A row of the input column: a single input, or a collecting input (a group) drawn as one pill. */
type InputItem = { kind: 'port'; port: PortDesc } | { kind: 'group'; name: string; members: PortDesc[]; slots: PortDesc[] };

/**
 * Groups the shown inputs. A collecting input shows a slot per wire and one free slot while it has room, so several
 * wires end at one pill and the next one has a place to land.
 */
export function inputItems(shown: readonly PortDesc[], linked: ReadonlySet<string>): InputItem[] {
  const items: InputItem[] = [];
  for (let i = 0; i < shown.length; ) {
    const port = shown[i]!;
    if (!port.group) {
      items.push({ kind: 'port', port });
      i++;
      continue;
    }
    const members: PortDesc[] = [];
    while (i < shown.length && shown[i]!.group === port.group) members.push(shown[i++]!);
    const used = members.filter((m) => linked.has(m.id));
    const free = members.find((m) => !linked.has(m.id));
    items.push({ kind: 'group', name: port.group, members, slots: free ? [...used, free] : used });
  }
  return items;
}

function GroupCell({ nodeId, item, linkInto, dragFrom }: { nodeId: string; item: Extract<InputItem, { kind: 'group' }>; linkInto(port: string): Link | null; dragFrom: DragOrigin }) {
  const used = item.members.filter((m) => linkInto(m.id)).length;
  const type = item.members[0]!.type;
  return (
    <span className={s.inCell} data-group title={`${item.name} · ${type} · up to ${item.members.length} wires`}>
      <span className={s.pill} data-type={type} style={{ height: item.slots.length * ROW_HEIGHT - 8 }} aria-hidden />
      {item.slots.map((port, k) => (
        <InputHandle key={port.id} nodeId={nodeId} port={port} link={linkInto(port.id)} dragFrom={dragFrom} style={{ top: k * ROW_HEIGHT + ROW_HEIGHT / 2 }} />
      ))}
      <span className={s.portName}>{item.name}</span>
      <span className={s.fallback}>
        {used} of {item.members.length}
      </span>
    </span>
  );
}

/** The value an unconnected input uses (its parameter or default), as short text with its unit ("90 °"). */
function defaultText(port: PortDesc, params: Record<string, unknown>): string | null {
  const value = port.param ? params[port.param] : port.default;
  if (value === undefined || value === null) return null;
  if (typeof value === 'boolean') return value ? 'on' : 'off';
  if (typeof value !== 'number') return String(value);
  const text = formatPortValue(value, port.decimals ?? 0);
  if (!port.unit) return text;
  return port.unit === '°' ? `${text}°` : `${text} ${port.unit}`;
}

interface OutputCellProps {
  nodeId: string;
  port: PortDesc | undefined;
  /** How many wires leave this output. */
  wires: number;
  dragFrom: DragOrigin;
}

/** An output's port: filled when wired, with the number of wires when more than one; a bool output glows while true. */
function OutputCell({ nodeId, port, wires, dragFrom }: OutputCellProps) {
  const value = useLiveValue(port ? `${nodeId}.${port.id}` : null);
  const flashing = usePulseFlash(port?.pulse ? value === true : false);
  if (!port) return <span />;
  const on = port.type === 'bool' && value === true;
  return (
    <span className={s.outCell} title={portTitle(port)}>
      <span className={s.portName}>{port.name}</span>
      <LiveValue port={port} value={value} />
      <Handle
        type="source"
        position={Position.Right}
        id={port.id}
        className={s.handle}
        data-type={port.type}
        data-filled={wires > 0 || flashing}
        data-on={on || undefined}
        data-flash={flashing || undefined}
        data-fits={fits(dragFrom, nodeId, port.id, 'source', port.type) ?? undefined}
        {...hoverProps(`${nodeId}.${port.id}`, 'source')}
      >
        {wires > 1 && (
          <span className={s.wireCount} title={`${wires} wires`}>
            {wires}
          </span>
        )}
      </Handle>
    </span>
  );
}

function LiveValue({ port, value }: { port: PortDesc; value: ReturnType<typeof useLiveValue> }) {
  if (port.type === 'bool') return null;
  if (value === undefined) return null;
  if (value === null) return <span className={s.value} data-invalid>--</span>;
  if (port.type === 'color' && typeof value === 'string') return <span className={s.swatch} style={{ background: value }} title={value} />;
  const text = formatPortValue(value, port.decimals ?? 1);
  return <span className={s.value}>{port.unit ? `${text} ${port.unit}` : text}</span>;
}

/** True for a short moment after a pulse output fired, so a 1-tick pulse is visible. */
function usePulseFlash(fired: boolean): boolean {
  const [flash, setFlash] = useState(false);
  useEffect(() => {
    if (!fired) return;
    setFlash(true);
    const timer = setTimeout(() => setFlash(false), PULSE_FLASH_MS);
    return () => clearTimeout(timer);
  }, [fired]);
  return flash;
}

// ---------------------------------------------------------------------------------------------------------------------
// Inline fields

/** The parameters worth editing on the node itself: defaults of unconnected inputs, then pinned (setting) ones. */
export function inlineParams(descriptor: NodeTypeDescriptor, connected: Set<string>, values: Record<string, ParamValue>): ParamDesc[] {
  const byId = new Map(descriptor.params.map((p) => [p.id, p]));
  const socket = descriptor.inputs
    .filter((port) => port.param && !connected.has(port.id))
    .map((port) => byId.get(port.param!))
    .filter((p): p is ParamDesc => Boolean(p));
  const pinned = descriptor.params.filter((p) => p.setting && !p.expert && !socket.includes(p));
  return [...socket, ...pinned]
    .filter((p) => !INSPECTOR_ONLY.has(p.type) && paramVisible(p, values))
    .slice(0, MAX_INLINE_FIELDS);
}

function InlineFields({ nodeId, params, values }: { nodeId: string; params: ParamDesc[]; values: Record<string, ParamValue> }) {
  if (params.length === 0) return null;
  return (
    <div className={`nodrag nowheel ${s.inline}`}>
      {params.map((param) => (
        <label key={param.id} className={s.inlineField}>
          <span className={s.inlineLabel}>{param.name}</span>
          <ParamControl
            param={resolveParam(param, values)}
            value={values[param.id]}
            size="s"
            onChange={(value) => void setNodeParams(nodeId, { [param.id]: value })}
          />
        </label>
      ))}
    </div>
  );
}

function UnknownNode({ node, selected }: { node: ConfigNode; selected: boolean }) {
  return (
    <div className={s.node} data-selected={selected} data-state="error" style={{ width: NODE_WIDTH }}>
      <div className={s.header}>
        <span className={s.title}>{node.ui?.label ?? node.id}</span>
      </div>
      <p className={s.unknown}>Unknown type "{node.type}". Install its driver or remove the module.</p>
    </div>
  );
}
