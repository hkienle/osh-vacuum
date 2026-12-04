/**
 * The bridge between the configuration document and React Flow: wires (edges) derived from links, port lookups, and
 * the range check behind the `↔` badge (PLAN §9.6). Pure functions; the canvas memoises them.
 */
import type { Edge } from '@xyflow/react';
import type { ConfigDoc, NodeCategory, PortDesc, PortType } from '../../protocol/messages';
import type { CatalogIndex } from '../../model/catalog';
import { findNode, nodeOf, portOf, slugNodeId, uniqueNodeId } from '../../model/graph';

export const NODE_WIDTH = 208;

/** Framing: pixels around the modules (React Flow 13 reads a number as px); the top leaves room for the toolbars. */
export const FIT_OPTIONS = { padding: { top: 72, right: 48, bottom: 48, left: 48 }, maxZoom: 1, duration: 200 } as const;
export const NODE_WIDTH_WIDE = 272;

/** Two numeric ranges that do not match, e.g. a 0–400 mm distance feeding a 0–100 % speed. */
export interface RangeMismatch {
  from: [number, number];
  to: [number, number];
  fromUnit: string | undefined;
  toUnit: string | undefined;
}

export type WireData = {
  type: PortType;
  /** Live key of the source port ("speed.value"). */
  fromKey: string;
  fromPort: PortDesc | undefined;
  mismatch: RangeMismatch | null;
};

export type Wire = Edge<WireData, 'wire'>;

export const wireId = (from: string, to: string): string => `${from}>${to}`;

/** One wire per link. Links to unknown nodes or ports are skipped (validation reports them). */
export function wiresOf(doc: ConfigDoc, catalog: CatalogIndex): Wire[] {
  const wires: Wire[] = [];
  for (const [from, to] of doc.links) {
    const out = outputDesc(doc, catalog, from);
    const inp = inputDesc(doc, catalog, to);
    if (!out || !inp) continue;
    wires.push({
      id: wireId(from, to),
      type: 'wire',
      source: nodeOf(from),
      sourceHandle: portOf(from),
      target: nodeOf(to),
      targetHandle: portOf(to),
      data: { type: out.type, fromKey: from, fromPort: out, mismatch: rangeMismatch(out, inp) },
    });
  }
  return wires;
}

export function outputDesc(doc: ConfigDoc, catalog: CatalogIndex, ref: string): PortDesc | undefined {
  const node = findNode(doc, nodeOf(ref));
  return node ? catalog.output(node.type, portOf(ref)) : undefined;
}

export function inputDesc(doc: ConfigDoc, catalog: CatalogIndex, ref: string): PortDesc | undefined {
  const node = findNode(doc, nodeOf(ref));
  return node ? catalog.input(node.type, portOf(ref)) : undefined;
}

/** Both ports are numbers with declared ranges, and the ranges differ. */
export function rangeMismatch(out: PortDesc, inp: PortDesc): RangeMismatch | null {
  if (out.type !== 'num' || inp.type !== 'num' || !out.range || !inp.range) return null;
  if (out.range[0] === inp.range[0] && out.range[1] === inp.range[1]) return null;
  return { from: out.range, to: inp.range, fromUnit: out.unit, toUnit: inp.unit };
}

/** Parameters of a Map Range node that bridges a mismatch. */
export function mapRangeParams(m: RangeMismatch): Record<string, number> {
  return { in_min: m.from[0], in_max: m.from[1], out_min: m.to[0], out_max: m.to[1] };
}

/** "0–400 mm" */
export function formatRange(range: [number, number], unit: string | undefined): string {
  return `${range[0]}–${range[1]}${unit ? ` ${unit}` : ''}`;
}

/** Inputs of a node that have a link. */
export function connectedInputs(links: ConfigDoc['links'], nodeId: string): Set<string> {
  const out = new Set<string>();
  for (const [, to] of links) if (nodeOf(to) === nodeId) out.add(portOf(to));
  return out;
}

/** Outputs of a node that have at least one link. */
export function connectedOutputs(links: ConfigDoc['links'], nodeId: string): Set<string> {
  const out = new Set<string>();
  for (const [from] of links) if (nodeOf(from) === nodeId) out.add(portOf(from));
  return out;
}

/**
 * Simple mode keeps a module's id in step with its label: `{ id }` when the label's slug gives a different id (made
 * unique among the other modules), nothing when it already matches.
 */
export function idFollowingLabel(doc: ConfigDoc, currentId: string, label: string): { id?: string } {
  const slug = slugNodeId(label);
  if (slug === currentId) return {};
  const others = { ...doc, nodes: doc.nodes.filter((n) => n.id !== currentId) };
  const id = uniqueNodeId(others, slug);
  return id === currentId ? {} : { id };
}

export const CATEGORY_LABEL: Record<NodeCategory, string> = {
  input: 'Input',
  output: 'Output',
  device: 'Qwiic device',
  logic: 'Logic',
  custom: 'Custom block',
  math: 'Math',
  time: 'Time',
  color_text: 'Color & Text',
  constant: 'Constant',
};
