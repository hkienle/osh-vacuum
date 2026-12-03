/**
 * A wire between two ports (PLAN §9.6): coloured by port type; a bool wire is solid while true and hollow while
 * false. Hovering shows value, type, unit and a 10 s line; a `↔` badge marks ranges that do not match and inserts a
 * pre-filled Map Range on click.
 */
import { memo, useState } from 'react';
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

export const WireEdge = memo(function WireEdge(props: EdgeProps<Wire>) {
  const { id, sourceX, sourceY, targetX, targetY, sourcePosition, targetPosition, selected, data } = props;
  const [hover, setHover] = useState(false);
  const [path, labelX, labelY] = getBezierPath({ sourceX, sourceY, targetX, targetY, sourcePosition, targetPosition });
  if (!data) return null;
  return (
    <>
      <WirePath id={id} path={path} type={data.type} fromKey={data.fromKey} selected={Boolean(selected)} />
      <path className={s.wireHit} d={path} onPointerEnter={() => setHover(true)} onPointerLeave={() => setHover(false)} />
      {(hover || data.mismatch) && (
        <EdgeLabelRenderer>
          <div className={s.wireLabel} style={{ transform: `translate(-50%, -50%) translate(${labelX}px, ${labelY}px)` }}>
            {data.mismatch && !hover && <MismatchBadge wire={props} />}
            {hover && <WireInfo data={data} />}
          </div>
        </EdgeLabelRenderer>
      )}
    </>
  );
});

/** The visible stroke. Only bool wires subscribe to live values (they change their look). */
function WirePath({ id, path, type, fromKey, selected }: { id: string; path: string; type: PortType; fromKey: string; selected: boolean }) {
  const value = useLiveValue(type === 'bool' ? fromKey : null);
  const hollow = type === 'bool' && value !== true;
  return (
    <g className={s.wire} data-type={type} data-selected={selected} data-hollow={hollow} data-invalid={value === null ? true : undefined}>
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

/** The line drawn while a connection is being dragged. */
export function ConnectionLine({ fromX, fromY, toX, toY, fromPosition, toPosition, connectionStatus }: ConnectionLineComponentProps) {
  const [path] = getBezierPath({ sourceX: fromX, sourceY: fromY, targetX: toX, targetY: toY, sourcePosition: fromPosition, targetPosition: toPosition });
  return (
    <g className={s.connectionLine} data-status={connectionStatus ?? 'none'}>
      <path d={path} />
    </g>
  );
}
