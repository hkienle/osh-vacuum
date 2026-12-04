/**
 * The configuration document and every edit to it, as pure functions (PLAN §4.7, §7.4).
 *
 * Each function takes a document and returns a new one; nothing here touches the store, the device or the DOM. The App
 * API commands call these functions, record undo history and send the result to the device as a preview.
 */
import { produce } from 'immer';
import type { ConfigDoc, ConfigNode, ParamValue, PortType, SettingPin } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import type { CatalogIndex } from './catalog';
import { firstFitting, formatPortRef, parsePortRef, portShown, typesCompatible, type PortRef } from './ports';
import { previousFits } from './wiring';

export const CONFIG_FORMAT = 1;
export const NODE_ID_PATTERN = /^[a-z][a-z0-9_]{0,15}$/;
/** The device names the board itself "system" (owner of the power monitor's I2C address), so no module may. */
export const RESERVED_NODE_ID = 'system';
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
  const taken = (id: string) => id === RESERVED_NODE_ID || Boolean(findNode(doc, id));
  const slug = slugNodeId(base);
  if (!taken(slug)) return slug;
  // A copy of "brush_2" becomes "brush_3", not "brush_2_2".
  const stem = slug.replace(/_\d+$/, '') || slug;
  for (let n = 2; ; n++) {
    const suffix = `_${n}`;
    const candidate = stem.slice(0, 16 - suffix.length) + suffix;
    if (!taken(candidate)) return candidate;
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

/**
 * Wires a freshly added node: `linkFrom` (an output) feeds its first compatible input, its first compatible output
 * feeds `linkTo` (an input). Used when a wire is dropped on empty canvas and a module is chosen there.
 */
export function wireNewNode(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  id: string,
  links: { linkFrom?: PortRef | undefined; linkTo?: PortRef | undefined },
): ConfigDoc {
  const node = requireNode(doc, id);
  const descriptor = catalog.get(node.type);
  // Only ports the node shows with its parameters (a display: the slots of the screens in use).
  const values = catalog.effectiveParams(node);
  let next = doc;
  if (links.linkFrom) {
    const source = requireNode(doc, links.linkFrom.node);
    const outType = catalog.output(source.type, links.linkFrom.port)?.type;
    const input = firstFitting(descriptor?.inputs ?? [], (p) => portShown(p, values) && Boolean(outType && typesCompatible(outType, p.type)));
    if (!input) throw new AppError('bad_args', `"${node.type}" has no input for ${formatPortRef(links.linkFrom)}`);
    next = connect(next, links.linkFrom, { node: id, port: input.id });
  }
  if (links.linkTo) {
    const target = requireNode(doc, links.linkTo.node);
    const inType = catalog.input(target.type, links.linkTo.port)?.type;
    const output = firstFitting(descriptor?.outputs ?? [], (p) => portShown(p, values) && Boolean(inType && typesCompatible(p.type, inType)));
    if (!output) throw new AppError('bad_args', `"${node.type}" has no output for ${formatPortRef(links.linkTo)}`);
    next = connect(next, { node: id, port: output.id }, links.linkTo);
  }
  return next;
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

/**
 * Removes nodes together with their links and pinned settings. When the device menu's display goes, the menu goes back
 * to the first display (a menu on a display that is gone opens where nobody sees it).
 */
export function removeNodes(doc: ConfigDoc, ids: readonly string[]): ConfigDoc {
  const gone = new Set(ids);
  return produce(doc, (draft) => {
    draft.nodes = draft.nodes.filter((n) => !gone.has(n.id));
    draft.links = draft.links.filter(([from, to]) => !gone.has(nodeOf(from)) && !gone.has(nodeOf(to)));
    draft.settings = (draft.settings ?? []).filter((s) => !gone.has(s.node));
    if (draft.menu && draft.menu.display !== undefined && gone.has(draft.menu.display)) {
      const { display: _display, ...rest } = draft.menu;
      if (Object.keys(rest).length) draft.menu = rest;
      else delete draft.menu;
    }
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

/** Renames a node id and/or sets its label; links, settings and the device menu's display follow. */
export function renameNode(doc: ConfigDoc, nodeId: string, change: { id?: string; label?: string }): ConfigDoc {
  requireNode(doc, nodeId);
  const newId = change.id ?? nodeId;
  if (newId !== nodeId) {
    if (!NODE_ID_PATTERN.test(newId)) throw new AppError('bad_args', `"${newId}" is not a valid id`);
    if (newId === RESERVED_NODE_ID) throw new AppError('bad_args', `"${newId}" is reserved for the board itself`);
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
    if (draft.menu && draft.menu.display === nodeId) draft.menu.display = newId;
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

/** The first input of `type` that `outputType` can feed, and the first output of the same family. */
function bridgePorts(catalog: CatalogIndex, type: string, outputType: PortType, inputType: PortType): { input: string; output: string } {
  const descriptor = catalog.get(type);
  if (!descriptor) throw new AppError('not_found', `Unknown module type "${type}"`);
  const input = descriptor.inputs.find((p) => typesCompatible(outputType, p.type));
  const output = descriptor.outputs.find((p) => typesCompatible(p.type, inputType));
  if (!input || !output) throw new AppError('bad_args', `"${type}" cannot sit between a ${outputType} output and a ${inputType} input`);
  return { input: input.id, output: output.id };
}

/**
 * Puts a new node into an existing path: `from → node.input`, `node.output → to`. The link `from → to` is replaced.
 * Used for "insert Map Range" on a range mismatch and over MCP. Returns the document and the new id.
 */
export function insertBetween(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  input: { type: string; from: PortRef; to: PortRef; params?: Record<string, ParamValue>; x: number; y: number },
): { doc: ConfigDoc; id: string } {
  const fromNode = requireNode(doc, input.from.node);
  const toNode = requireNode(doc, input.to.node);
  const outType = catalog.output(fromNode.type, input.from.port)?.type;
  const inType = catalog.input(toNode.type, input.to.port)?.type;
  if (!outType || !inType) throw new AppError('not_found', 'Unknown port');
  const ports = bridgePorts(catalog, input.type, outType, inType);
  const added = addNode(doc, catalog, { type: input.type, params: input.params ?? {}, x: input.x, y: input.y });
  const wiredIn = connect(added.doc, input.from, { node: added.id, port: ports.input });
  return { doc: connect(wiredIn, { node: added.id, port: ports.output }, input.to), id: added.id };
}

/**
 * Links `from` → `to` through a new Previous value module (one tick of delay), which makes a feedback loop allowed.
 * Used when a wire that would close a loop is dropped anyway. Returns the document and the new module's id.
 */
export function connectThroughPrevious(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  input: { from: PortRef; to: PortRef; x: number; y: number },
): { doc: ConfigDoc; id: string } {
  const outType = catalog.output(requireNode(doc, input.from.node).type, input.from.port)?.type;
  const inType = catalog.input(requireNode(doc, input.to.node).type, input.to.port)?.type;
  if (!outType || !inType) throw new AppError('not_found', 'Unknown port');
  if (!catalog.get('previous')) throw new AppError('not_found', 'This firmware has no Previous value module');
  if (!previousFits(outType, inType)) throw new AppError('bad_args', `A Previous value cannot carry ${outType} into ${inType}`);
  const added = addNode(doc, catalog, { type: 'previous', x: input.x, y: input.y });
  const wiredIn = connect(added.doc, input.from, { node: added.id, port: 'in' });
  return { doc: connect(wiredIn, { node: added.id, port: 'out' }, input.to), id: added.id };
}

/**
 * Puts an existing module into a link (a module dragged onto a wire): `from` → its first free fitting input, its first
 * fitting output → `to`, at `at`. Only ports the module shows count; throws when none fits.
 */
export function insertNodeInto(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  input: { node: string; from: PortRef; to: PortRef; at?: { x: number; y: number } | undefined },
): ConfigDoc {
  const node = requireNode(doc, input.node);
  const descriptor = catalog.get(node.type);
  const outType = catalog.output(requireNode(doc, input.from.node).type, input.from.port)?.type;
  const inType = catalog.input(requireNode(doc, input.to.node).type, input.to.port)?.type;
  if (!descriptor || !outType || !inType) throw new AppError('not_found', 'Unknown module or port');
  if (input.node === input.from.node || input.node === input.to.node) throw new AppError('bad_args', 'The module is already at an end of this link');
  const values = catalog.effectiveParams(node);
  const taken = new Set(doc.links.filter(([, t]) => nodeOf(t) === input.node).map(([, t]) => portOf(t)));
  const into = firstFitting(descriptor.inputs, (p) => !taken.has(p.id) && portShown(p, values) && typesCompatible(outType, p.type));
  const out = firstFitting(descriptor.outputs, (p) => portShown(p, values) && typesCompatible(p.type, inType));
  if (!into || !out) throw new AppError('bad_args', `"${catalog.title(node)}" has no free input and output that fit this link`);
  let next = disconnect(doc, input.to, input.from);
  next = connect(next, input.from, { node: input.node, port: into.id });
  next = connect(next, { node: input.node, port: out.id }, input.to);
  return input.at ? moveNodes(next, { [input.node]: input.at }) : next;
}

// ---------------------------------------------------------------------------------------------------------------------
// Fragments (copy, paste, duplicate)

/** A piece of a graph: some nodes and the links between them. */
export interface Fragment {
  nodes: ConfigNode[];
  links: [string, string][];
}

/** The given nodes and the links that stay inside them. */
export function extractFragment(doc: ConfigDoc, ids: readonly string[]): Fragment {
  const keep = new Set(ids);
  return {
    nodes: doc.nodes.filter((n) => keep.has(n.id)).map((n) => structuredClone(n)),
    links: doc.links.filter(([from, to]) => keep.has(nodeOf(from)) && keep.has(nodeOf(to))).map(([f, t]) => [f, t]),
  };
}

/**
 * Inserts a fragment with fresh ids, shifted by `offset`. Resource conflicts (two motors) are not prevented here:
 * validation flags them, as for any other edit. Unknown types are rejected.
 */
export function insertFragment(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  fragment: Fragment,
  offset: { x: number; y: number },
): { doc: ConfigDoc; ids: string[] } {
  const renamed = new Map<string, string>();
  let next = doc;
  for (const node of fragment.nodes) {
    if (!catalog.has(node.type)) throw new AppError('not_found', `Unknown module type "${node.type}"`);
    const id = uniqueNodeId(next, node.id);
    renamed.set(node.id, id);
    next = produce(next, (draft) => {
      draft.nodes.push({
        ...structuredClone(node),
        id,
        ui: { ...(node.ui ?? { x: 0, y: 0 }), x: (node.ui?.x ?? 0) + offset.x, y: (node.ui?.y ?? 0) + offset.y },
      });
    });
  }
  const swap = (ref: string) => `${renamed.get(nodeOf(ref))}.${portOf(ref)}`;
  next = produce(next, (draft) => {
    for (const [from, to] of fragment.links) {
      if (renamed.has(nodeOf(from)) && renamed.has(nodeOf(to))) draft.links.push([swap(from), swap(to)]);
    }
  });
  return { doc: next, ids: [...renamed.values()] };
}

// ---------------------------------------------------------------------------------------------------------------------
// I2C multiplexer

/** The PCA9546's default address (A0–A2 open), used when no scan has reported where the multiplexer is. */
export const DEFAULT_MUX_ADDR = 0x70;

/**
 * Declares the multiplexer (`i2c.mux`) when a module sits behind one of its channels (`mux_ch` 0–3) and the
 * configuration has none yet, so adding a module found behind a multiplexer just works. `found` is the address the
 * last scan reported. An existing declaration is kept, also when no module uses a channel any more: an unused
 * multiplexer costs one byte per transaction and nothing else.
 */
export function declareMux(doc: ConfigDoc, catalog: CatalogIndex, found?: string | number | null): ConfigDoc {
  if (doc.i2c?.mux != null) return doc;
  const behind = doc.nodes.some((node) => Number(catalog.effectiveParams(node)['mux_ch'] ?? -1) >= 0);
  if (!behind) return doc;
  const addr = found == null ? DEFAULT_MUX_ADDR : typeof found === 'number' ? found : parseInt(found, 16);
  return produce(doc, (draft) => {
    draft.i2c = { ...(draft.i2c ?? {}), mux: `0x${addr.toString(16).toUpperCase().padStart(2, '0')}` };
  });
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

/** Modules that are new or changed in `after` (parameters, type, label, links into or out of them). */
export function changedNodeIds(before: ConfigDoc, after: ConfigDoc): string[] {
  const old = new Map(before.nodes.map((n) => [n.id, JSON.stringify({ ...n, ui: { label: n.ui?.label } })]));
  const changed = new Set(after.nodes.filter((n) => old.get(n.id) !== JSON.stringify({ ...n, ui: { label: n.ui?.label } })).map((n) => n.id));
  const oldLinks = new Set(before.links.map((l) => l.join('>')));
  for (const [from, to] of after.links) {
    if (!oldLinks.has(`${from}>${to}`)) [nodeOf(from), nodeOf(to)].forEach((id) => changed.add(id));
  }
  return [...changed].filter((id) => after.nodes.some((n) => n.id === id));
}

/**
 * The working graph differs from the stored configuration (behaviour or layout). Without a stored one, any module is
 * an unsaved change.
 */
export function hasUnsavedEdits(doc: ConfigDoc, stored: ConfigDoc | null): boolean {
  if (!stored) return doc.nodes.length > 0;
  return JSON.stringify(doc) !== JSON.stringify(stored);
}

/** Canonical JSON of a document without canvas positions, for "is it different from the stored one?". */
export function behaviourKey(doc: ConfigDoc): string {
  const nodes = doc.nodes.map(({ id, type, params }) => ({ id, type, params: params ?? {} }));
  return JSON.stringify({ i2c: doc.i2c ?? null, nodes, links: doc.links, settings: doc.settings ?? [] });
}
