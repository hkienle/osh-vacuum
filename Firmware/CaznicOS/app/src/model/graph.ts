/**
 * The configuration document and every edit to it, as pure functions (PLAN §4.7, §7.4).
 *
 * Each function takes a document and returns a new one; nothing here touches the store, the device or the DOM. The App
 * API commands call these functions, record undo history and send the result to the device as a preview.
 */
import { produce } from 'immer';
import type { ConfigDoc, ConfigNode, ParamValue, SettingPin } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import type { CatalogIndex } from './catalog';
import { formatPortRef, parsePortRef, type PortRef } from './ports';

export const CONFIG_FORMAT = 1;
export const NODE_ID_PATTERN = /^[a-z][a-z0-9_]{0,15}$/;
export const CONFIG_ID_PATTERN = /^[a-z0-9-]{1,32}$/;

/** A new, empty configuration document. */
export function emptyConfig(id: string, name: string): ConfigDoc {
  return { caznic: CONFIG_FORMAT, id, name, nodes: [], links: [], settings: [] };
}

export function findNode(doc: ConfigDoc, id: string): ConfigNode | undefined {
  return doc.nodes.find((n) => n.id === id);
}

function requireNode(doc: ConfigDoc, id: string): ConfigNode {
  const node = findNode(doc, id);
  if (!node) throw new AppError('not_found', `No module "${id}"`);
  return node;
}

// ---------------------------------------------------------------------------------------------------------------------
// Ids

/** Turns a label into a node id: "Speed levels" → "speed_levels" (≤ 16 chars, starts with a letter). */
export function slugNodeId(text: string): string {
  const base = text
    .toLowerCase()
    .replace(/^drv:/, '')
    .replace(/[^a-z0-9]+/g, '_')
    .replace(/^[^a-z]+/, '')
    .replace(/_+$/, '')
    .slice(0, 16);
  return base || 'node';
}

/** Turns a name into a configuration id: "Laser Input" → "laser-input". */
export function slugConfigId(text: string): string {
  const base = text
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-+|-+$/g, '')
    .slice(0, 32);
  return base || 'config';
}

/** A node id not used in the document, derived from `base` ("motor", "motor_2", …). */
export function uniqueNodeId(doc: ConfigDoc, base: string): string {
  const stem = slugNodeId(base);
  if (!findNode(doc, stem)) return stem;
  for (let n = 2; ; n++) {
    const suffix = `_${n}`;
    const candidate = stem.slice(0, 16 - suffix.length) + suffix;
    if (!findNode(doc, candidate)) return candidate;
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Nodes

export interface AddNodeInput {
  type: string;
  id?: string;
  params?: Record<string, ParamValue>;
  label?: string;
  x: number;
  y: number;
}

/** Adds a node. Returns the new document and the id that was used. */
export function addNode(doc: ConfigDoc, catalog: CatalogIndex, input: AddNodeInput): { doc: ConfigDoc; id: string } {
  const descriptor = catalog.get(input.type);
  if (!descriptor) throw new AppError('not_found', `Unknown module type "${input.type}"`);
  const id = input.id ?? uniqueNodeId(doc, descriptor.driver?.id ?? descriptor.type);
  if (!NODE_ID_PATTERN.test(id)) throw new AppError('bad_args', `"${id}" is not a valid id (a–z, 0–9, _; ≤ 16)`);
  if (findNode(doc, id)) throw new AppError('exists', `A module "${id}" already exists`);
  const params = stripDefaults(catalog, input.type, input.params ?? {});
  const next = produce(doc, (draft) => {
    draft.nodes.push({
      id,
      type: input.type,
      ...(Object.keys(params).length ? { params } : {}),
      ui: { x: Math.round(input.x), y: Math.round(input.y), ...(input.label ? { label: input.label } : {}) },
    });
    for (const param of descriptor.params) {
      if (param.setting) (draft.settings ??= []).push({ node: id, param: param.id });
    }
  });
  return { doc: next, id };
}

/** Removes nodes together with their links and pinned settings. */
export function removeNodes(doc: ConfigDoc, ids: readonly string[]): ConfigDoc {
  const gone = new Set(ids);
  return produce(doc, (draft) => {
    draft.nodes = draft.nodes.filter((n) => !gone.has(n.id));
    draft.links = draft.links.filter(([from, to]) => !gone.has(nodeOf(from)) && !gone.has(nodeOf(to)));
    draft.settings = (draft.settings ?? []).filter((s) => !gone.has(s.node));
  });
}

/** Sets parameter values; values equal to the type default are dropped so documents stay small. */
export function setParams(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  nodeId: string,
  values: Record<string, ParamValue>,
): ConfigDoc {
  const node = requireNode(doc, nodeId);
  for (const key of Object.keys(values)) {
    if (!catalog.param(node.type, key)) throw new AppError('bad_args', `"${nodeId}" has no parameter "${key}"`);
  }
  const merged = stripDefaults(catalog, node.type, { ...(node.params ?? {}), ...values });
  return produce(doc, (draft) => {
    const target = draft.nodes.find((n) => n.id === nodeId)!;
    if (Object.keys(merged).length) target.params = merged;
    else delete target.params;
  });
}

/** Renames a node id and/or sets its label; links and settings follow. */
export function renameNode(doc: ConfigDoc, nodeId: string, change: { id?: string; label?: string }): ConfigDoc {
  requireNode(doc, nodeId);
  const newId = change.id ?? nodeId;
  if (newId !== nodeId) {
    if (!NODE_ID_PATTERN.test(newId)) throw new AppError('bad_args', `"${newId}" is not a valid id`);
    if (findNode(doc, newId)) throw new AppError('exists', `A module "${newId}" already exists`);
  }
  const swap = (ref: string) => (nodeOf(ref) === nodeId ? `${newId}.${portOf(ref)}` : ref);
  return produce(doc, (draft) => {
    const node = draft.nodes.find((n) => n.id === nodeId)!;
    node.id = newId;
    if (change.label !== undefined) {
      node.ui ??= { x: 0, y: 0 };
      if (change.label) node.ui.label = change.label;
      else delete node.ui.label;
    }
    draft.links = draft.links.map(([from, to]) => [swap(from), swap(to)]);
    for (const pin of draft.settings ?? []) if (pin.node === nodeId) pin.node = newId;
  });
}

/** Moves nodes on the canvas. Unknown ids are ignored (the canvas may lag behind an edit). */
export function moveNodes(doc: ConfigDoc, positions: Record<string, { x: number; y: number }>): ConfigDoc {
  return produce(doc, (draft) => {
    for (const node of draft.nodes) {
      const pos = positions[node.id];
      if (!pos) continue;
      node.ui = { ...(node.ui ?? {}), x: Math.round(pos.x), y: Math.round(pos.y) };
    }
  });
}

// ---------------------------------------------------------------------------------------------------------------------
// Links

/** Links an output to an input. An existing link into the same input is replaced (one link per input). */
export function connect(doc: ConfigDoc, from: PortRef, to: PortRef): ConfigDoc {
  requireNode(doc, from.node);
  requireNode(doc, to.node);
  if (from.node === to.node) throw new AppError('bad_args', 'A module cannot feed itself directly');
  const target = formatPortRef(to);
  return produce(doc, (draft) => {
    draft.links = draft.links.filter(([, t]) => t !== target);
    draft.links.push([formatPortRef(from), target]);
  });
}

/** Removes the link into `to` (and, if given, only when it comes from `from`). */
export function disconnect(doc: ConfigDoc, to: PortRef, from?: PortRef): ConfigDoc {
  const target = formatPortRef(to);
  const source = from ? formatPortRef(from) : null;
  return produce(doc, (draft) => {
    draft.links = draft.links.filter(([f, t]) => !(t === target && (source === null || f === source)));
  });
}

/** The link feeding an input, if any. */
export function linkInto(doc: ConfigDoc, to: PortRef): PortRef | null {
  const target = formatPortRef(to);
  const link = doc.links.find(([, t]) => t === target);
  return link ? parsePortRef(link[0]) : null;
}

// ---------------------------------------------------------------------------------------------------------------------
// Settings pins

export function setSettingPins(doc: ConfigDoc, pins: SettingPin[]): ConfigDoc {
  return produce(doc, (draft) => {
    draft.settings = pins.map((p) => ({ ...p }));
  });
}

export function togglePin(doc: ConfigDoc, nodeId: string, paramId: string): ConfigDoc {
  const pinned = (doc.settings ?? []).some((s) => s.node === nodeId && s.param === paramId);
  return produce(doc, (draft) => {
    const list = (draft.settings ??= []);
    if (pinned) draft.settings = list.filter((s) => !(s.node === nodeId && s.param === paramId));
    else list.push({ node: nodeId, param: paramId });
  });
}

export function isPinned(doc: ConfigDoc, nodeId: string, paramId: string): boolean {
  return (doc.settings ?? []).some((s) => s.node === nodeId && s.param === paramId);
}

// ---------------------------------------------------------------------------------------------------------------------
// Helpers

/** Node id of a "node.port" reference. */
export function nodeOf(ref: string): string {
  return ref.slice(0, ref.indexOf('.'));
}

/** Port id of a "node.port" reference. */
export function portOf(ref: string): string {
  return ref.slice(ref.indexOf('.') + 1);
}

function stripDefaults(
  catalog: CatalogIndex,
  type: string,
  values: Record<string, ParamValue>,
): Record<string, ParamValue> {
  const defaults = catalog.defaults(type);
  const out: Record<string, ParamValue> = {};
  for (const [key, value] of Object.entries(values)) {
    if (!sameValue(value, defaults[key])) out[key] = value;
  }
  return out;
}

export function sameValue(a: unknown, b: unknown): boolean {
  if (Array.isArray(a) && Array.isArray(b)) return a.length === b.length && a.every((v, i) => v === b[i]);
  if (typeof a === 'string' && typeof b === 'string') return a.toLowerCase() === b.toLowerCase();
  return a === b;
}

/** Canonical JSON of a document without canvas positions, for "is it different from the stored one?". */
export function behaviourKey(doc: ConfigDoc): string {
  const nodes = doc.nodes.map(({ id, type, params }) => ({ id, type, params: params ?? {} }));
  return JSON.stringify({ i2c: doc.i2c ?? null, nodes, links: doc.links, settings: doc.settings ?? [] });
}
