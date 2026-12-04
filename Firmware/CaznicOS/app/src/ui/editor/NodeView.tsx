/**
 * A module on the canvas (PLAN §9.6 "Node anatomy"): title bar with category glyph, label and state stripe; inputs
 * left and outputs right in rows, each output with its live value; a few inline fields below. Fixed width.
 * Everything is read from the store by node id, so the canvas only passes the id.
 */
import { memo, useEffect, useState, type KeyboardEvent } from 'react';
import { Handle, Position, useConnection, type Node, type NodeProps } from '@xyflow/react';
import s from './editor.module.css';
import { getState, useStore } from '../../state/store';
import { useLiveValue } from '../../state/live';
import { act } from '../../api';
import { findNode } from '../../model/graph';
import { nodeTitle, paramVisible, resolveParam } from '../../model/catalog';
import { typesCompatible, visiblePorts } from '../../model/ports';
import type { ConfigNode, NodeTypeDescriptor, ParamDesc, ParamValue, PortDesc, PortType } from '../../protocol/messages';
import { Badge, Tooltip } from '../components';
import { ParamControl } from '../params/ParamField';
import { useExpert } from '../hooks';
import { formatPortValue } from '../format';
import { CategoryGlyph } from './CategoryGlyph';
import { NODE_WIDTH, NODE_WIDTH_WIDE, connectedInputs, connectedOutputs, idFollowingLabel } from './graph-view';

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
  const rows = Math.max(shownInputs.length, shownOutputs.length);

  return (
    <div className={s.node} data-selected={selected} data-state={status ?? 'ok'} style={{ width: descriptor.wide ? NODE_WIDTH_WIDE : NODE_WIDTH }}>
      <NodeHeader node={node} descriptor={descriptor} />
      <div className={s.rows}>
        {Array.from({ length: rows }, (_, i) => (
          <div className={s.row} key={i}>
            <InputCell nodeId={id} port={shownInputs[i]} values={values} inlined={inlined} connected={inputs} dragFrom={dragFrom} />
            <OutputCell nodeId={id} port={shownOutputs[i]} connected={outputs} dragFrom={dragFrom} />
          </div>
        ))}
      </div>
      <InlineFields nodeId={id} params={inline} values={values} />
      {/* Keyed by time: every new AI change mounts it again, so the flash runs once per change. */}
      {aiAt !== null && <span key={aiAt} className={s.aiFlash} aria-hidden />}
    </div>
  );
});

// ---------------------------------------------------------------------------------------------------------------------
// Header

function NodeHeader({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const expert = useExpert();
  const [editing, setEditing] = useState(false);
  const title = nodeTitle(node, descriptor);
  return (
    <div className={s.header} onDoubleClick={() => setEditing(true)}>
      <span className={s.glyph}>
        <CategoryGlyph category={descriptor.category} />
      </span>
      {editing ? (
        <TitleEditor node={node} initial={title} onDone={() => setEditing(false)} />
      ) : (
        <span className={s.title} title="Double-click to rename">
          {title}
        </span>
      )}
      {expert && !editing && <span className={s.nodeId}>{node.id}</span>}
      <NodeBadges node={node} descriptor={descriptor} />
    </div>
  );
}

/** In Simple mode the id follows the label; in Expert mode the id is edited separately (inspector). */
function TitleEditor({ node, initial, onDone }: { node: ConfigNode; initial: string; onDone(): void }) {
  const expert = useExpert();
  const [draft, setDraft] = useState(initial);
  const commit = () => {
    const label = draft.trim();
    onDone();
    if (!label || label === initial) return;
    const follow = expert ? {} : idFollowingLabel(getState().graph.doc, node.id, label);
    void act('graph.rename_node', { node: node.id, label, ...follow });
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

function NodeBadges({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const status = useStore((st) => st.device.nodeStatus[node.id]);
  const disarmed = useStore((st) => st.graph.preview && !st.device.sys?.safety.armed);
  const drivesOutputs = descriptor.resources.some((r) => r === 'motor' || r === 'brush');
  return (
    <>
      {drivesOutputs && disarmed && (
        <Tooltip content="Motor and brush stay off during a preview until outputs are armed. The values show what they would do.">
          <span>
            <Badge tone="warn">disarmed</Badge>
          </span>
        </Tooltip>
      )}
      {status && status.state !== 'ok' && status.state !== 'disarmed' && (
        <Tooltip content={status.err?.msg ?? STATE_TEXT[status.state]}>
          <span>
            <Badge tone={status.state === 'missing' || status.state === 'error' ? 'error' : 'warn'}>{STATE_LABEL[status.state]}</Badge>
          </span>
        </Tooltip>
      )}
    </>
  );
}

const STATE_LABEL: Record<string, string> = { init: 'starting', missing: 'not found', error: 'error', overrun: 'slow' };
const STATE_TEXT: Record<string, string> = {
  init: 'The module is starting up.',
  missing: 'The device does not answer. Check the cable and the address.',
  error: 'The module reported an error.',
  overrun: 'The module takes longer than its poll interval.',
};

// ---------------------------------------------------------------------------------------------------------------------
// Ports

type DragOrigin = { nodeId: string; portType: PortType; side: 'source' | 'target' } | null;

/** The port a connection is being dragged from, so every handle can show whether it fits. */
function useDragOrigin(): DragOrigin {
  const key = useConnection((c) => (c.inProgress ? `${c.fromNode.id}|${c.fromHandle.id ?? ''}|${c.fromHandle.type}` : null));
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  if (!key) return null;
  const [nodeId, portId, side] = key.split('|') as [string, string, 'source' | 'target'];
  const node = findNode(doc, nodeId);
  const port = node && (side === 'source' ? catalog.output(node.type, portId) : catalog.input(node.type, portId));
  return port ? { nodeId, portType: port.type, side } : null;
}

/** Whether a handle can take the connection being dragged; null when nothing is dragged. */
function fits(origin: DragOrigin, nodeId: string, side: 'source' | 'target', type: PortType): boolean | null {
  if (!origin) return null;
  if (origin.side === side || origin.nodeId === nodeId) return false;
  return side === 'target' ? typesCompatible(origin.portType, type) : typesCompatible(type, origin.portType);
}

function portTitle(port: PortDesc): string {
  const range = port.range ? ` · ${port.range[0]}–${port.range[1]}` : '';
  const unit = port.unit ? ` ${port.unit}` : '';
  return `${port.name} · ${port.type}${range}${unit}${port.info ? `\n${port.info}` : ''}`;
}

interface InputCellProps {
  nodeId: string;
  port: PortDesc | undefined;
  /** The node's effective parameters. */
  values: Record<string, ParamValue>;
  /** Parameters shown as inline fields. */
  inlined: Set<string>;
  connected: Set<string>;
  dragFrom: DragOrigin;
}

function InputCell({ nodeId, port, values, inlined, connected, dragFrom }: InputCellProps) {
  if (!port) return <span />;
  const linked = connected.has(port.id);
  const fallback = linked || (port.param && inlined.has(port.param)) ? null : defaultText(port, values);
  return (
    <span className={s.inCell} title={portTitle(port)}>
      <Handle
        type="target"
        position={Position.Left}
        id={port.id}
        className={s.handle}
        data-type={port.type}
        data-filled={linked}
        data-fits={fits(dragFrom, nodeId, 'target', port.type) ?? undefined}
      />
      <span className={s.portName}>{port.name}</span>
      {fallback !== null && <span className={s.fallback}>{fallback}</span>}
    </span>
  );
}

/** The value an unconnected input uses (its parameter or default), as short text. */
function defaultText(port: PortDesc, params: Record<string, unknown>): string | null {
  const value = port.param ? params[port.param] : port.default;
  if (value === undefined || value === null) return null;
  if (typeof value === 'boolean') return value ? 'on' : 'off';
  return typeof value === 'number' ? formatPortValue(value, port.decimals ?? 0) : String(value);
}

interface OutputCellProps {
  nodeId: string;
  port: PortDesc | undefined;
  connected: Set<string>;
  dragFrom: DragOrigin;
}

function OutputCell({ nodeId, port, connected, dragFrom }: OutputCellProps) {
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
        data-filled={on || flashing || (port.type !== 'bool' && connected.has(port.id))}
        data-flash={flashing || undefined}
        data-fits={fits(dragFrom, nodeId, 'source', port.type) ?? undefined}
      />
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
            onChange={(value) => void act('graph.set_params', { node: nodeId, params: { [param.id]: value } })}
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
