/**
 * Automatic canvas layout ("Tidy"): columns by topological depth, left to right, rows in the previous order.
 * Used by the Tidy button, by `graph.layout` over MCP and for imported documents without positions.
 */
import type { ConfigDoc } from '../protocol/messages';
import type { CatalogIndex } from './catalog';
import { nodeOf } from './graph';

const COLUMN_WIDTH = 288;
const ROW_GAP = 32;
const HEADER_HEIGHT = 36;
const ROW_HEIGHT = 24;
const ORIGIN = { x: 40, y: 40 };

/** Estimated rendered height of a node, matching the editor's node anatomy. */
export function estimateNodeHeight(catalog: CatalogIndex, type: string): number {
  const descriptor = catalog.get(type);
  const rows = Math.max(descriptor?.inputs.length ?? 0, descriptor?.outputs.length ?? 0, 1);
  return HEADER_HEIGHT + rows * ROW_HEIGHT + 12;
}

/** New positions for `only` (default: all nodes). Nodes keep their relative order inside a column. */
export function tidyLayout(
  doc: ConfigDoc,
  catalog: CatalogIndex,
  only?: readonly string[],
): Record<string, { x: number; y: number }> {
  const depth = computeDepths(doc);
  const columns = new Map<number, string[]>();
  const sorted = [...doc.nodes].sort((a, b) => (a.ui?.y ?? 0) - (b.ui?.y ?? 0));
  for (const node of sorted) {
    const d = depth.get(node.id) ?? 0;
    (columns.get(d) ?? columns.set(d, []).get(d)!).push(node.id);
  }
  const positions: Record<string, { x: number; y: number }> = {};
  for (const [d, ids] of columns) {
    let y = ORIGIN.y;
    for (const id of ids) {
      const node = doc.nodes.find((n) => n.id === id)!;
      if (!only || only.includes(id)) positions[id] = { x: ORIGIN.x + d * COLUMN_WIDTH, y };
      y += estimateNodeHeight(catalog, node.type) + ROW_GAP;
    }
  }
  return positions;
}

/** Longest path from any source, ignoring edges out of `previous` nodes (they close feedback loops). */
function computeDepths(doc: ConfigDoc): Map<string, number> {
  const depth = new Map<string, number>(doc.nodes.map((n) => [n.id, 0]));
  const delay = new Set(doc.nodes.filter((n) => n.type === 'previous').map((n) => n.id));
  const edges = doc.links.map(([f, t]) => [nodeOf(f), nodeOf(t)] as const).filter(([f]) => !delay.has(f));
  for (let pass = 0; pass < doc.nodes.length; pass++) {
    let changed = false;
    for (const [from, to] of edges) {
      const next = (depth.get(from) ?? 0) + 1;
      if (next > (depth.get(to) ?? 0)) {
        depth.set(to, next);
        changed = true;
      }
    }
    if (!changed) break;
  }
  return depth;
}
