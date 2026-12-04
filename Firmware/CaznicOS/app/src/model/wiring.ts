/**
 * Wiring rules of the node editor (proposal §9.1): which ports a dropped wire goes to, collecting inputs, feedback
 * loops, ports a parameter change would hide, and the line that explains a type that does not fit. Pure functions over
 * the document and the catalog, shared by the canvas, the inspector and the graph commands.
 */
import type { ConfigDoc, ParamValue, PortDesc, PortType } from '../protocol/messages';
import type { CatalogIndex } from './catalog';
import { formatPortRef, parsePortRef, portShown, typesCompatible, visiblePorts, type PortRef } from './ports';

const nodeOfRef = (ref: string): string => ref.slice(0, ref.indexOf('.'));

// ---------------------------------------------------------------------------------------------------------------------
// Collecting inputs

/** The inputs of a collecting input ("group"): the port's consecutive neighbours with the same group name. */
export function groupMembers(descriptor: { inputs: readonly PortDesc[] }, portId: string): PortDesc[] {
  const index = descriptor.inputs.findIndex((p) => p.id === portId);
  const group = descriptor.inputs[index]?.group;
  if (index < 0 || !group) return [];
  let first = index;
  while (first > 0 && descriptor.inputs[first - 1]!.group === group) first--;
  let last = index;
  while (last + 1 < descriptor.inputs.length && descriptor.inputs[last + 1]!.group === group) last++;
  return descriptor.inputs.slice(first, last + 1);
}

/** Inputs of a node that have a link. */
export function linkedInputs(doc: ConfigDoc, nodeId: string): Set<string> {
  const out = new Set<string>();
  for (const [, to] of doc.links) if (nodeOfRef(to) === nodeId) out.add(to.slice(nodeId.length + 1));
  return out;
}

/**
 * Where a wire dropped on `to` lands: on a collecting input whose port is taken, the group's first free input (several
 * wires end there); otherwise `to` itself (a taken input is replaced).
 */
export function landingInput(doc: ConfigDoc, catalog: CatalogIndex, to: PortRef): PortRef {
  const node = doc.nodes.find((n) => n.id === to.node);
  const descriptor = node && catalog.get(node.type);
  if (!descriptor) return to;
  const members = groupMembers(descriptor, to.port);
  const linked = linkedInputs(doc, to.node);
  if (members.length === 0 || !linked.has(to.port)) return to;
  const free = members.find((p) => !linked.has(p.id));
  return free ? { node: to.node, port: free.id } : to;
}

/** The link a wire dropped on `to` would replace, if any (none on a collecting input with room). */
export function replacedLink(doc: ConfigDoc, catalog: CatalogIndex, to: PortRef): [string, string] | null {
  const landing = landingInput(doc, catalog, to);
  const target = formatPortRef(landing);
  return doc.links.find(([, t]) => t === target) ?? null;
}

// ---------------------------------------------------------------------------------------------------------------------
// Dropping a wire on a module's body

/**
 * The port a wire dropped on a module's body connects to. Dragged from an output (`side` 'source'): the module's first
 * shown, free input that fits. Dragged from an input: its first shown output that fits (outputs take any number of
 * wires). Null when there is none.
 */
export function bodyDropPort(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  nodeId: string,
  drag: { type: PortType; side: 'source' | 'target'; node: string },
  expert: boolean,
): PortRef | null {
  if (nodeId === drag.node) return null;
  const node = doc.nodes.find((n) => n.id === nodeId);
  const descriptor = node && catalog.get(node.type);
  if (!node || !descriptor) return null;
  const values = catalog.effectiveParams(node);
  if (drag.side === 'source') {
    const linked = linkedInputs(doc, nodeId);
    const shown = visiblePorts(descriptor.inputs, linked, expert, values);
    const free = shown.find((p) => !linked.has(p.id) && typesCompatible(drag.type, p.type));
    return free ? { node: nodeId, port: free.id } : null;
  }
  const linked = new Set(doc.links.filter(([from]) => nodeOfRef(from) === nodeId).map(([from]) => from.slice(nodeId.length + 1)));
  const output = visiblePorts(descriptor.outputs, linked, expert, values).find((p) => typesCompatible(p.type, drag.type));
  return output ? { node: nodeId, port: output.id } : null;
}

// ---------------------------------------------------------------------------------------------------------------------
// Feedback loops

/** Whether a node type is a unit delay that may close a feedback loop (Previous value, Remember). */
export function breaksLoops(catalog: CatalogIndex, type: string): boolean {
  const descriptor = catalog.get(type);
  // Catalogs from firmware before the flag: Previous value was the only one.
  return descriptor?.breaks_loops ?? type === 'previous';
}

/**
 * Whether linking `from` → `to` closes a feedback loop without a unit delay in it: `to`'s module already feeds
 * `from`'s module along links that do not leave a delay. Linking a module to itself is a loop too.
 */
export function wouldLoop(doc: ConfigDoc, catalog: CatalogIndex, from: PortRef, to: PortRef): boolean {
  if (from.node === to.node) return true;
  const typeOf = new Map(doc.nodes.map((n) => [n.id, n.type]));
  if (breaksLoops(catalog, typeOf.get(from.node) ?? '')) return false;
  const next = new Map<string, string[]>();
  for (const [a, b] of doc.links) {
    const source = nodeOfRef(a);
    if (breaksLoops(catalog, typeOf.get(source) ?? '')) continue;
    (next.get(source) ?? next.set(source, []).get(source)!).push(nodeOfRef(b));
  }
  const seen = new Set<string>([to.node]);
  const queue = [to.node];
  while (queue.length) {
    const id = queue.shift()!;
    if (id === from.node) return true;
    for (const n of next.get(id) ?? []) {
      if (!seen.has(n)) {
        seen.add(n);
        queue.push(n);
      }
    }
  }
  return false;
}

/** The Previous value module carries numbers (and on/off, which converts): whether it can sit in a link of these types. */
export function previousFits(outType: PortType, inType: PortType): boolean {
  return typesCompatible(outType, 'num') && typesCompatible('num', inType);
}

// ---------------------------------------------------------------------------------------------------------------------
// Ports a parameter change hides

/**
 * The links that use ports of `nodeId` which the new parameter values would hide (`show_if`), e.g. the slots of a
 * screen that is switched to a type with fewer slots.
 */
export function linksHiddenBy(doc: ConfigDoc, catalog: CatalogIndex, nodeId: string, params: Record<string, ParamValue>): [string, string][] {
  const node = doc.nodes.find((n) => n.id === nodeId);
  const descriptor = node && catalog.get(node.type);
  if (!node || !descriptor) return [];
  const before = catalog.effectiveParams(node);
  const after = { ...before, ...params };
  const hidden = new Set(
    [...descriptor.inputs, ...descriptor.outputs].filter((p) => portShown(p, before) && !portShown(p, after)).map((p) => p.id),
  );
  if (hidden.size === 0) return [];
  return doc.links.filter(([from, to]) => {
    const a = parsePortRef(from);
    const b = parsePortRef(to);
    return (a?.node === nodeId && hidden.has(a.port)) || (b?.node === nodeId && hidden.has(b.port));
  });
}

// ---------------------------------------------------------------------------------------------------------------------
// Types that do not fit

const TYPE_LABEL: Record<PortType, string> = { num: 'number', bool: 'on/off', color: 'color', text: 'text' };
const TYPES: PortType[] = ['num', 'bool', 'color', 'text'];

function list(items: string[]): string {
  return items.length < 2 ? (items[0] ?? '') : `${items.slice(0, -1).join(', ')} and ${items[items.length - 1]}`;
}

/** "number" / "on/off" / "color" / "text" */
export function typeLabel(type: PortType): string {
  return TYPE_LABEL[type];
}

/**
 * Why a dragged wire does not fit a port: "A color output only goes into color inputs." or "A number input only
 * takes number and on/off outputs." `dragged` is the type and side of the port the wire comes from.
 */
export function mismatchText(dragged: { type: PortType; side: 'source' | 'target' }, other: PortType): string {
  if (dragged.side === 'source') {
    const into = TYPES.filter((t) => typesCompatible(dragged.type, t)).map(typeLabel);
    return `${cap(typeLabel(dragged.type))} does not go into ${typeLabel(other)}: a ${typeLabel(dragged.type)} output only goes into ${list(into)} inputs.`;
  }
  const from = TYPES.filter((t) => typesCompatible(t, dragged.type)).map(typeLabel);
  return `${cap(typeLabel(other))} does not go into ${typeLabel(dragged.type)}: a ${typeLabel(dragged.type)} input only takes ${list(from)} outputs.`;
}

function cap(text: string): string {
  return text.charAt(0).toUpperCase() + text.slice(1);
}
