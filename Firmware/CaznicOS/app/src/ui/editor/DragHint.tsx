/**
 * The line next to the pointer while a wire is dragged (proposal §9.1): which wire a drop replaces ("replaces Speed ›
 * Value", and that wire turns dashed), why a port refuses the wire (a type that does not fit, a loop), where a drop on
 * a module's body goes, and that letting a picked-up wire go on empty canvas removes it.
 */
import { useEffect, useMemo } from 'react';
import { useConnection, useReactFlowStoreApi, useViewportStore } from '@xyflow/react';
import s from './editor.module.css';
import { useStore } from '../../state/store';
import { formatPortRef, type PortRef } from '../../model/ports';
import { mismatchText, replacedLink } from '../../model/wiring';
import { inputDesc, outputDesc, wireId } from './graph-view';
import { setEditor, useEditor } from './editor-state';
import { bodyTarget, canBreakLoop, dragDoc, judge, moduleAt } from './wire-drag';
import { portLabel } from './ContextMenu';

interface Hint {
  text: string | null;
  tone: 'info' | 'warn' | 'error';
  /** The wire a drop here would replace. */
  replacing: string | null;
}

const NONE: Hint = { text: null, tone: 'info', replacing: null };

export function DragHint() {
  const api = useReactFlowStoreApi();
  const connection = useConnection();
  const lifted = useEditor((st) => st.lifted);
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const width = useViewportStore((st) => st.width);
  // On a phone the finger covers what is next to it, and the canvas is too narrow for a line beside it.
  const pinned = width < PIN_BELOW;

  const key = connection.inProgress
    ? [connection.fromNode.id, connection.fromHandle.id, connection.fromHandle.type, connection.toHandle?.nodeId, connection.toHandle?.id, connection.toHandle?.type, Math.round(connection.pointer.x / 8), Math.round(connection.pointer.y / 8)].join('|')
    : null;

  const hint = useMemo<Hint>(() => {
    if (!connection.inProgress) return NONE;
    const side = connection.fromHandle.type;
    const fixed: PortRef = { node: connection.fromNode.id, port: connection.fromHandle.id ?? '' };
    const fixedRef = formatPortRef(fixed);
    const own = side === 'source' ? outputDesc(doc, catalog, fixedRef) : inputDesc(doc, catalog, fixedRef);
    if (!own) return NONE;
    const ends = (other: PortRef) => (side === 'source' ? { from: fixed, to: other } : { from: other, to: fixed });

    const explain = (other: PortRef): Hint => {
      const { from, to } = ends(other);
      const verdict = judge(from, to);
      if (verdict.ok) {
        const old = side === 'source' ? replacedLink(dragDoc(), catalog, to) : null;
        return old ? { text: `replaces ${portLabel(doc, catalog, old[0], 'source')}`, tone: 'warn', replacing: wireId(old[0], old[1]) } : NONE;
      }
      if (verdict.reason === 'loop') {
        return canBreakLoop(from, to)
          ? { text: 'Would make a loop – release to insert a Previous value', tone: 'warn', replacing: null }
          : { text: 'Would make a loop. A loop needs a Previous value, which only carries numbers and on/off.', tone: 'error', replacing: null };
      }
      if (verdict.reason === 'type') {
        const otherDesc = side === 'source' ? inputDesc(doc, catalog, formatPortRef(other)) : outputDesc(doc, catalog, formatPortRef(other));
        return otherDesc ? { text: mismatchText({ type: own.type, side }, otherDesc.type), tone: 'error', replacing: null } : NONE;
      }
      return NONE;
    };

    const to = connection.toHandle;
    if (to) return to.type === side ? NONE : explain({ node: to.nodeId, port: to.id ?? '' });

    const rect = api.optionsStore.getState().domNode?.getBoundingClientRect();
    const module = rect ? moduleAt({ x: rect.left + connection.pointer.x, y: rect.top + connection.pointer.y }) : null;
    if (module && module !== fixed.node) {
      const other = bodyTarget(module, fixed, side, own.type);
      if (!other) return { text: side === 'source' ? 'No free input here fits' : 'No output here fits', tone: 'info', replacing: null };
      const explained = explain(other);
      if (explained.text && explained.tone !== 'info') return explained;
      return { text: `connects to ${portLabel(doc, catalog, formatPortRef(other), side === 'source' ? 'target' : 'source')}`, tone: 'info', replacing: null };
    }
    if (lifted) return { text: 'Let go here to remove the wire', tone: 'info', replacing: null };
    return NONE;
    // `key` stands for the parts of the connection the hint reads.
  }, [key, lifted, doc, catalog, api]);

  useEffect(() => {
    if (useEditor.getState().replacing !== hint.replacing) setEditor({ replacing: hint.replacing });
  }, [hint.replacing]);
  useEffect(() => () => setEditor({ replacing: null }), []);

  if (!connection.inProgress || !hint.text) return null;
  return (
    <div className={s.dragHint} data-tone={hint.tone} data-pinned={pinned || undefined} role="status" style={pinned ? undefined : hintPosition(connection.pointer, width)}>
      {hint.text}
    </div>
  );
}

/** The hint's width on a wide canvas (editor.module.css .dragHint), and the gap to the pointer. */
const HINT = { width: 280, min: 200, gap: 16 } as const;
/** Below this canvas width the hint sits along the top of the canvas instead of next to the finger. */
const PIN_BELOW = 640;

/** Down-right of the pointer, or down-left of it where the canvas ends: the hint keeps its width. */
function hintPosition(pointer: { x: number; y: number }, width: number): { left: number; top: number; maxWidth: number } {
  const room = width - pointer.x - HINT.gap - 8;
  if (room >= HINT.min) return { left: pointer.x + HINT.gap, top: pointer.y + HINT.gap, maxWidth: Math.min(HINT.width, room) };
  const maxWidth = Math.min(HINT.width, Math.max(HINT.min, pointer.x - HINT.gap - 8));
  return { left: Math.max(8, pointer.x - HINT.gap - maxWidth), top: pointer.y + HINT.gap, maxWidth };
}
