/**
 * What is wired into a dashboard block's input (Dashboard value, chart, peak): the source port, its name, and the unit
 * and decimals the block shows. A block's own `unit` and `decimals` win; empty or "auto" take them from the source port,
 * so a value wired from the battery's current reads "A" with the current's decimals without any setting.
 */
import { useMemo } from 'react';
import type { ConfigDoc, ConfigNode, ParamValue, PortDesc } from '../../../protocol/messages';
import type { CatalogIndex } from '../../../model/catalog';
import { parsePortRef, portName } from '../../../model/ports';
import { useStore } from '../../../state/store';

/** Decimals when neither the block nor its source says. */
export const DEFAULT_DECIMALS = 1;
/** Dashboard blocks whose output carries the unit and decimals of their own input (a peak wired on to a value). */
const PASS_THROUGH = new Set(['big_value', 'peak']);
/** How far a unit is followed through such blocks. */
const MAX_DEPTH = 4;

export interface InputFormat {
  /** "" when nobody states one. */
  unit: string;
  decimals: number;
  /** The output wired into the input, "node.port", or null when the input is not wired. */
  source: string | null;
  /** That output as people read it: "Battery · Current". */
  label: string | null;
}

/** The output wired into `target` ("node.port"), or null. */
export function sourceOf(doc: Pick<ConfigDoc, 'links'>, target: string): string | null {
  return doc.links.find(([, to]) => to === target)?.[0] ?? null;
}

interface SourcePort {
  node: ConfigNode;
  port: PortDesc;
}

function sourcePort(doc: ConfigDoc, catalog: CatalogIndex, ref: string): SourcePort | null {
  const parsed = parsePortRef(ref);
  const node = parsed && doc.nodes.find((n) => n.id === parsed.node);
  const port = node && parsed ? catalog.output(node.type, parsed.port) : undefined;
  return node && port ? { node, port } : null;
}

/** "Battery · Current": the source block's title and its port's name. */
export function sourceLabel(doc: ConfigDoc, catalog: CatalogIndex, ref: string): string {
  const source = sourcePort(doc, catalog, ref);
  if (!source) return ref;
  return `${catalog.title(source.node)} · ${portName(source.port, catalog.effectiveParams(source.node))}`;
}

/** The block's own unit, else the source's; "" when neither has one. */
export function resolveUnit(own: ParamValue | undefined, source: string | undefined): string {
  const text = typeof own === 'string' ? own.trim() : '';
  return text || source || '';
}

/** The block's own decimals (0…3; "auto" or anything else means: ask the source), else the source's, else 1. */
export function resolveDecimals(own: ParamValue | undefined, source: number | undefined): number {
  const n = typeof own === 'number' ? own : typeof own === 'string' && /^\d$/.test(own.trim()) ? Number(own) : NaN;
  if (Number.isInteger(n) && n >= 0 && n <= 6) return n;
  return source ?? DEFAULT_DECIMALS;
}

/**
 * Unit and decimals of a source port. A port without them that comes out of a dashboard block (a peak wired on into a
 * value) has those of that block.
 */
export function sourceFormat(doc: ConfigDoc, catalog: CatalogIndex, ref: string, depth = 0): { unit?: string; decimals?: number } {
  const source = sourcePort(doc, catalog, ref);
  if (!source) return {};
  const { port, node } = source;
  const own = { ...(port.unit ? { unit: port.unit } : {}), ...(port.decimals !== undefined ? { decimals: port.decimals } : {}) };
  const widget = catalog.get(node.type)?.dashboard?.widget;
  if ((port.unit && port.decimals !== undefined) || !widget || !PASS_THROUGH.has(widget) || depth >= MAX_DEPTH) return own;
  const inner = inputFormat(doc, catalog, node.id, 'value', depth + 1);
  return { unit: own.unit ?? (inner.unit || undefined), decimals: own.decimals ?? inner.decimals };
}

/** Unit, decimals and source of one input of a dashboard block, after the block's `unit` and `decimals` parameters. */
export function inputFormat(doc: ConfigDoc, catalog: CatalogIndex, nodeId: string, input: string, depth = 0): InputFormat {
  const node = doc.nodes.find((n) => n.id === nodeId);
  const params = node ? catalog.effectiveParams(node) : {};
  const source = sourceOf(doc, `${nodeId}.${input}`);
  const from = source ? sourceFormat(doc, catalog, source, depth) : {};
  return {
    unit: resolveUnit(params.unit, from.unit),
    decimals: resolveDecimals(params.decimals, from.decimals),
    source,
    label: source ? sourceLabel(doc, catalog, source) : null,
  };
}

/** `inputFormat` for the working configuration, recomputed when it changes. */
export function useInputFormat(nodeId: string, input: string): InputFormat {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  return useMemo(() => inputFormat(doc, catalog, nodeId, input), [doc, catalog, nodeId, input]);
}

/** The block's effective parameter values in the working configuration. */
export function useNodeParams(nodeId: string): Record<string, ParamValue> {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  return useMemo(() => {
    const node = doc.nodes.find((n) => n.id === nodeId);
    return node ? catalog.effectiveParams(node) : {};
  }, [doc, catalog, nodeId]);
}
