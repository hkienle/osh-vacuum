/**
 * The one path every graph edit takes: record undo history, validate locally, update the store and send the result to
 * the device as a preview. Graph commands compute a new document with the pure functions in model/graph.ts and hand it
 * to `commitEdit`.
 */
import type { ConfigDoc, ParamValue } from '../protocol/messages';
import { validateConfig } from '../model/validate';
import { changedNodeIds, declareMux } from '../model/graph';
import { History } from '../state/history';
import { getState, patch } from '../state/store';
import { preview } from '../device/preview';
import { getSession } from '../device/session';

export const history = new History();

/** Repeated changes of one parameter within this window are one undo step (dragging a slider, scrubbing). */
const COALESCE_MS = 1200;
let lastParamKey: string | null = null;
let lastParamAt = 0;

export type EditKind =
  /** Nodes or links changed: the device reloads the graph. */
  | { kind: 'structure' }
  /** One parameter changed: sent live without a reload. */
  | { kind: 'param'; node: string; param: string; value: ParamValue }
  /** Only canvas positions or labels changed: nothing to send. */
  | { kind: 'layout' };

/**
 * Applies a new working document. Returns the problems found by local validation. A module behind a multiplexer
 * channel brings the multiplexer's declaration with it (see `declareMux`); that changes the bus setup, so the device
 * reloads the graph instead of taking a live parameter.
 */
export function commitEdit(next: ConfigDoc, edit: EditKind, opts: { recordHistory?: boolean } = {}) {
  const state = getState();
  const before = state.graph.doc;
  if (next === before) return state.graph.problems;
  const declared = declareMux(next, state.catalog.index, state.device.bus?.mux?.addr);
  if (opts.recordHistory !== false && !continuesLastEdit(edit)) history.record(before);
  return applyDoc(declared, declared === next ? edit : { kind: 'structure' });
}

/** True when `edit` changes the same parameter as the previous edit, shortly after it. */
function continuesLastEdit(edit: EditKind): boolean {
  const key = edit.kind === 'param' ? `${edit.node}.${edit.param}` : null;
  const now = Date.now();
  const continues = key !== null && key === lastParamKey && now - lastParamAt < COALESCE_MS;
  lastParamKey = key;
  lastParamAt = now;
  return continues;
}

/**
 * Ends the current run of merged parameter edits. Undo and redo call it: an edit right after them starts a new undo
 * step, even of the same parameter, instead of joining a step that history no longer holds.
 */
export function endEditMerge(): void {
  lastParamKey = null;
  lastParamAt = 0;
}

/** Replaces the working document without touching history (undo, redo, load). */
export function applyDoc(doc: ConfigDoc, edit: EditKind) {
  const problems = validateConfig(doc, getState().catalog.index, getState().device.hello?.limits);
  patch('graph', { doc, problems, canUndo: history.canUndo, canRedo: history.canRedo });
  if (getSession()) sendPreview(doc, edit);
  return problems;
}

/** Marks the modules an AI command changed, so the editor can show where the AI worked. */
export function noteAiEdit(before: ConfigDoc, after: ConfigDoc): void {
  if (before === after) return;
  const ids = changedNodeIds(before, after);
  if (ids.length) patch('ui', { aiChanged: { ids, at: Date.now() } });
}

function sendPreview(doc: ConfigDoc, edit: EditKind): void {
  if (edit.kind === 'structure') preview.scheduleLoad(doc);
  else if (edit.kind === 'param') preview.scheduleParam(edit.node, edit.param, edit.value);
}
