/**
 * A wire between two ports (PLAN §9.6, proposal §9.1): coloured by port type; a bool wire is solid while true and
 * hollow while false. Hovering shows value, type, unit and a 10 s line; a `↔` badge marks ranges that do not match and
 * inserts a pre-filled Map Range on click. Selected (click or tap), it carries a bar with Insert module and Remove. It
 * lights up while its port is hovered or its module selected, fades while picked up, turns dashed while a dragged wire
 * would replace it, and highlights while a dragged module would go into it.
 */
import { memo, useState } from 'react';
import { Plus, Trash } from 'lucide-react';
import { EdgeLabelRenderer, getBezierPath, type ConnectionLineComponentProps, type EdgeProps } from '@xyflow/react';
import s from './editor.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import { live, useLiveValue } from '../../state/live';
import { formatPortValue } from '../format';
import { Tooltip } from '../components';
import { sparkPoints } from '../dashboard/widgets/spark';
import { formatRange, mapRangeParams, type Wire } from './graph-view';
import type { PortType } from '../../protocol/messages';
import { useEditor } from './editor-state';
import { openInsertMenu } from './ContextMenu';

const ICON = { size: 14, strokeWidth: 1.5 };

export const WireEdge = memo(function WireEdge(props: EdgeProps<Wire>) {
  const { id, source, target, sourceX, sourceY, targetX, targetY, sourcePosition, targetPosition, selected, data } = props;
  const [hover, setHover] = useState(false);
  const [path, labelX, labelY] = getBezierPath({ sourceX, sourceY, targetX, targetY, sourcePosition, targetPosition });
  const to = `${target}.${props.targetHandleId ?? ''}`;
  const from = data?.fromKey ?? `${source}.${props.sourceHandleId ?? ''}`;
  const state = useWireState(id, from, to, source, target);
  if (!data) return null;
  const showInfo = hover && !selected && !state.lifted;
  return (
    <>
      <WirePath id={id} path={path} type={data.type} fromKey={data.fromKey} selected={Boolean(selected)} state={state} />
      <path className={s.wireHit} d={path} data-wire={id} onPointerEnter={() => setHover(true)} onPointerLeave={() => setHover(false)} />
      {(showInfo || selected || data.mismatch) && !state.lifted && (
        <EdgeLabelRenderer>
          <div className={s.wireLabel} style={{ transform: `translate(-50%, -50%) translate(${labelX}px, ${labelY}px)` }} data-wire={id}>
            {selected ? <WireBar from={from} to={to} /> : data.mismatch && !showInfo && <MismatchBadge wire={props} />}
            {showInfo && <WireInfo data={data} />}
          </div>
        </EdgeLabelRenderer>
      )}
    </>
  );
});

interface WireState {
  /** Its port is hovered or one of its modules is selected. */
  lit: boolean;
  /** Picked up and being dragged elsewhere. */
  lifted: boolean;
  /** A dragged wire would replace it. */
  replaced: boolean;
  /** A dragged module would go into it. */
  inserting: boolean;
}

function useWireState(id: string, from: string, to: string, source: string, target: string): WireState {
  const hovered = useEditor((st) => (st.hoverPort ? (st.hoverPort.side === 'source' ? st.hoverPort.ref === from : st.hoverPort.ref === to) : false));
  const lifted = useEditor((st) => st.lifted === id);
  const replaced = useEditor((st) => st.replacing === id);
  const inserting = useEditor((st) => st.insertInto === id);
  const chosen = useStore((st) => st.graph.selection.includes(source) || st.graph.selection.includes(target));
  return { lit: hovered || chosen, lifted, replaced, inserting };
}

/** The visible stroke. Only bool wires subscribe to live values (they change their look). */
function WirePath({ id, path, type, fromKey, selected, state }: { id: string; path: string; type: PortType; fromKey: string; selected: boolean; state: WireState }) {
  const value = useLiveValue(type === 'bool' ? fromKey : null);
  const hollow = type === 'bool' && value !== true;
  return (
    <g
      className={s.wire}
      data-type={type}
      data-selected={selected}
      data-hollow={hollow}
      data-invalid={value === null ? true : undefined}
      data-lit={state.lit || undefined}
      data-lifted={state.lifted || undefined}
      data-replaced={state.replaced || undefined}
      data-inserting={state.inserting || undefined}
    >
      <path id={id} className={s.wireStroke} d={path} />
      {hollow && <path className={s.wireCore} d={path} />}
    </g>
  );
}

function WireInfo({ data }: { data: NonNullable<Wire['data']> }) {
  const value = useLiveValue(data.fromKey);
  const now = performance.now();
  const history = data.type === 'num' || data.type === 'bool' ? live.history(data.fromKey, 10, now) : null;
  const port = data.fromPort;
  const text = formatPortValue(value, port?.decimals ?? 1);
  return (
    <div className={s.wireInfo}>
      <span className="value">
        {text}
        {port?.unit && value !== null && value !== undefined ? ` ${port.unit}` : ''}
      </span>
      <span className="label">
        {data.type}
        {port?.range ? ` · ${formatRange(port.range, port.unit)}` : ''}
      </span>
      {history && (
        <svg className={s.wireSpark} viewBox="0 0 120 28" preserveAspectRatio="none" aria-hidden>
          <polyline points={sparkPoints(history.t, history.v, now)} />
        </svg>
      )}
    </div>
  );
}

function MismatchBadge({ wire }: { wire: EdgeProps<Wire> }) {
  const catalog = useStore((st) => st.catalog.index);
  const mismatch = wire.data?.mismatch;
  if (!mismatch || !catalog.has('map_range')) return null;
  // Only parameters this firmware's Map Range knows.
  const params = Object.fromEntries(Object.entries(mapRangeParams(mismatch)).filter(([id]) => catalog.param('map_range', id)));
  const insert = () =>
    void act('graph.insert_between', {
      type: 'map_range',
      from: `${wire.source}.${wire.sourceHandleId}`,
      to: `${wire.target}.${wire.targetHandleId}`,
      params,
    });
  const text = `${formatRange(mismatch.from, mismatch.fromUnit)} feeds ${formatRange(mismatch.to, mismatch.toUnit)}. Click to insert a Map Range that converts it.`;
  return (
    <Tooltip content={text}>
      <button type="button" className={`nodrag nopan ${s.mismatch}`} onClick={insert} aria-label="Insert Map Range">
        ↔
      </button>
    </Tooltip>
  );
}

/** The bar on a selected wire: Insert module (the add menu, filtered to modules that fit into it) and Remove. */
function WireBar({ from, to }: { from: string; to: string }) {
  return (
    <div className={`nodrag nopan ${s.wireBar}`} role="toolbar" aria-label="Wire">
      <button
        type="button"
        className={s.wireBarButton}
        onClick={(e) => {
          const rect = e.currentTarget.getBoundingClientRect();
          openInsertMenu(from, to, { x: rect.left, y: rect.bottom + 4 });
        }}
      >
        <Plus {...ICON} /> Insert module
      </button>
      <button type="button" className={s.wireBarButton} data-danger onClick={() => void act('graph.disconnect', { to, from })}>
        <Trash {...ICON} /> Remove
      </button>
    </div>
  );
}

/** The line drawn while a connection is being dragged. */
export function ConnectionLine({ fromX, fromY, toX, toY, fromPosition, toPosition, connectionStatus }: ConnectionLineComponentProps) {
  const [path] = getBezierPath({ sourceX: fromX, sourceY: fromY, targetX: toX, targetY: toY, sourcePosition: fromPosition, targetPosition: toPosition });
  return (
    <g className={s.connectionLine} data-status={connectionStatus ?? 'none'}>
      <path d={path} />
    </g>
  );
}
