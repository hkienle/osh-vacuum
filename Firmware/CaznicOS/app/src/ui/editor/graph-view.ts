/**
 * The bridge between the configuration document and React Flow: wires (edges) derived from links, port lookups, and
 * the range check behind the `↔` badge (PLAN §9.6). Pure functions; the canvas memoises them.
 */
import type { Edge } from '@xyflow/react';
import type { ConfigDoc, ConfigNode, NodeCategory, PortDesc, PortType } from '../../protocol/messages';
import { formatAddr, parseAddr, type CatalogIndex } from '../../model/catalog';
import { findNode, nodeOf, portOf, slugNodeId, uniqueNodeId } from '../../model/graph';

export const NODE_WIDTH = 208;
export const NODE_WIDTH_WIDE = 272;

/** The phone layout of the editor (editor.module.css): the canvas on top, no overview map. */
export const NARROW_QUERY = '(max-width: 640px)';
/** The overview map in the canvas's bottom-right corner (Expert mode, wider screens). */
export const MINIMAP = { width: 160, height: 100, margin: 15 } as const;
/**
 * On a phone the first view frames the modules no smaller than this: ports stay large enough to touch, and the rest
 * of the configuration is a pan away.
 */
const PHONE_MIN_ZOOM = 0.6;

export const narrowScreen = (): boolean => (typeof window !== 'undefined' && window.matchMedia?.(NARROW_QUERY).matches) || false;

/** Whether the overview map shows: Expert mode, on a screen wider than a phone (on a phone it would cover the canvas). */
export const minimapShown = (expert: boolean, narrow = narrowScreen()): boolean => expert && !narrow;

/**
 * Framing: pixels around the modules (React Flow 13 reads a number as px). The top leaves room for the toolbars, the
 * bottom for the overview map where it shows.
 */
export function fitOptions(minimap: boolean) {
  const bottom = minimap ? MINIMAP.height + 2 * MINIMAP.margin + 16 : 48;
  return { padding: { top: 72, right: 48, bottom, left: 48 }, maxZoom: 1, duration: 200 };
}

/** Framing for "Show everything", Tidy and F, with the overview map as it shows now. */
export const fitNow = (expert: boolean) => fitOptions(minimapShown(expert));

/** The first view of a configuration: on a phone the modules are framed no smaller than PHONE_MIN_ZOOM. */
export function initialFitOptions(minimap: boolean, narrow: boolean) {
  return { ...fitOptions(minimap), ...(narrow ? { minZoom: PHONE_MIN_ZOOM } : {}) };
}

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

/**
 * Whether Simple mode may change a module's id along with its label: only for a module that the device neither runs
 * as applied nor keeps stored, i.e. one added in the unsaved changes. The device keeps a module's set values and its
 * Remember and Timer values under its id, so an applied module keeps its id and only its label changes.
 */
export function idMayFollowLabel(stored: ConfigDoc | null, doc: ConfigDoc, nodeId: string, setValues: Readonly<Record<string, unknown>> = {}): boolean {
  if (stored && stored.id === doc.id && stored.nodes.some((n) => n.id === nodeId)) return false;
  return !Object.keys(setValues).some((key) => key.startsWith(`${nodeId}.`));
}

/** Address of the on-board current sensor (INA237). */
const BOARD_SENSOR_ADDR = 0x45;

/**
 * An I2C claim "i2c:<channel>:<addr>" of a module: its multiplexer channel (null on the main bus) and its address. The
 * address may be written in decimal or hex ("105", "0x69"), the channel as -1 or "none" for the main bus.
 */
export function i2cClaim(resource: string): { channel: number | null; addr: number } | null {
  const match = /^i2c:([^:]*):(.+)$/.exec(resource);
  if (!match) return null;
  const addr = parseAddr(match[2]);
  if (Number.isNaN(addr)) return null;
  const channel = Number(match[1]);
  return { channel: match[1] === '' || !Number.isFinite(channel) || channel < 0 ? null : channel, addr };
}

const RESOURCE_NAMES: Record<string, string> = {
  battery: 'Battery',
  brush: 'Brush',
  motor: 'Motor',
  ntc: 'Temperature sensor',
  statled: 'Status LED',
  'uart:j40': 'J40 UART',
};

/** What a module uses, in words: "I2C 0x69", "I2C 0x40 · mux channel 2", "Button TRIG", "LED pixels 0–7". */
export function resourceLabel(resource: string): string {
  const i2c = i2cClaim(resource);
  if (i2c) return `I2C ${formatAddr(i2c.addr)}${i2c.channel === null ? '' : ` · mux channel ${i2c.channel}`}`;
  const colon = resource.indexOf(':');
  const kind = colon < 0 ? resource : resource.slice(0, colon);
  const rest = colon < 0 ? '' : resource.slice(colon + 1);
  if (kind === 'btn') return `Button ${rest.toUpperCase()}`;
  if (kind === 'pin') return `J40 pin ${rest.toUpperCase()}`;
  if (kind === 'spi' && rest.startsWith('cs:')) return `J40 chip select ${rest.slice(3).toUpperCase()}`;
  const led = /^led:(\d+)\+(\d+)$/.exec(resource);
  if (led) {
    const first = Number(led[1]);
    const count = Number(led[2]);
    return count === 1 ? `LED pixel ${first}` : `LED pixels ${first}–${first + count - 1}`;
  }
  return RESOURCE_NAMES[resource] ?? resource;
}

/** Another module, or a part of the device, that answers at a module's I2C address. */
export interface AddressClash {
  addr: number;
  /** The other module's id, or null for a part of the device (current sensor, multiplexer). */
  with: string | null;
}

/**
 * Whether a module's I2C address clashes: another module on the same bus (and multiplexer channel) has it, or a part
 * of the device answers there (the current sensor at 0x45, the multiplexer). Simple mode shows the address only then.
 */
export function addressClash(doc: ConfigDoc, catalog: CatalogIndex, nodeId: string): AddressClash | null {
  const node = findNode(doc, nodeId);
  if (!node) return null;
  const mux = doc.i2c?.mux == null ? null : parseAddr(doc.i2c.mux);
  const claims = (n: Pick<ConfigNode, 'type' | 'params'>) => catalog.resources(n).flatMap((r) => i2cClaim(r) ?? []);
  for (const claim of claims(node)) {
    // As the checks (model/validate.ts) see it: the device's own parts answer on every channel.
    if (claim.addr === BOARD_SENSOR_ADDR || claim.addr === mux) return { addr: claim.addr, with: null };
    const other = doc.nodes.find((n) => n.id !== nodeId && claims(n).some((c) => c.addr === claim.addr && c.channel === claim.channel));
    if (other) return { addr: claim.addr, with: other.id };
  }
  return null;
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
