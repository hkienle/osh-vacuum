import type { DevEntry } from '../proto';
import { INA_ADDR } from '../proto';
import { hex2 } from '../catalog';

type Slot = Pick<DevEntry, 'id' | 'type' | 'addr' | 'mux' | 'name'>;

/** PROTOCOL.md: same address and same mux channel, or same address and one of them on the main bus. */
export function clash(a: Slot, b: Slot): boolean {
  return a.addr === b.addr && (a.mux === b.mux || a.mux === null || b.mux === null);
}

/** Reason why `cand` cannot be selected next to `selected`, or null. */
export function conflictReason(cand: Slot, selected: Slot[]): string | null {
  if (cand.addr === INA_ADDR) return `${hex2(INA_ADDR)} belegt: INA237`;
  for (const s of selected) {
    if (s.id === cand.id) continue;
    if (s.type === 'pca9546' && cand.type !== 'pca9546' && s.addr === cand.addr) return `${hex2(s.addr)} belegt: ${s.name}`;
    if (clash(cand, s)) return `${hex2(cand.addr)} belegt: ${s.name}`;
  }
  return null;
}

/** All pairwise conflicts in a selection, keyed by device id. */
export function conflictMap(selected: Slot[]): Record<string, string> {
  const out: Record<string, string> = {};
  for (const d of selected) {
    const r = conflictReason(d, selected);
    if (r) out[d.id] = r;
  }
  return out;
}
