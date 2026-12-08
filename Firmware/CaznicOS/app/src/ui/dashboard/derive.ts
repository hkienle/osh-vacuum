/**
 * Turns the working graph and the catalog into the dashboard's module cards (PLAN §7.7).
 *
 * No widget is wired to a node type: a card is built from the descriptor's `dashboard` block (a composite widget such
 * as the IMU cube) or from the `widget` hints on its output ports. A new driver therefore gets a card for free. The
 * on-board hardware (buttons, motor, brush, battery, LED strip, temperature) has fixed places in the live column and
 * the controls bar, so it gets no card here.
 */
import type { ConfigDoc, ConfigNode, NodeTypeDescriptor, PortDesc } from '../../protocol/messages';
import { formatAddr, parseAddr, type CatalogIndex } from '../../model/catalog';
import { visiblePorts } from '../../model/ports';

export const PORT_WIDGETS = ['value', 'bar', 'gauge', 'thermo', 'slider', 'dial', 'toggle', 'touch', 'color', 'spark'] as const;
export type PortWidget = (typeof PORT_WIDGETS)[number];

export const COMPOSITE_WIDGETS = ['imu', 'touchpad', 'display', 'control', 'big_value', 'chart', 'peak'] as const;
export type CompositeWidget = (typeof COMPOSITE_WIDGETS)[number];

/** Node types shown in the live column or the controls bar instead of as a card. */
const FIXED_TYPES = new Set(['button', 'motor', 'brush', 'battery', 'led_strip', 'ntc', 'chip_temp', 'device', 'status_led']);

export interface PortItem {
  /** Live key "node.port". */
  key: string;
  port: PortDesc;
  widget: PortWidget;
}

export interface Composite {
  widget: CompositeWidget;
  /** Widget role → live key, e.g. pitch → "imu.pitch". Empty when the descriptor maps no roles (the widget knows its ports). */
  ports: Record<string, string>;
  /** Widget role → port descriptor (range, unit, decimals). */
  descs: Record<string, PortDesc>;
}

export interface ModuleCard {
  node: string;
  title: string;
  type: string;
  /** "0x44" for Qwiic devices. */
  address: string | null;
  /** Columns the card spans. */
  size: 1 | 2;
  composite: Composite | null;
  ports: PortItem[];
}

/** Cards for the configuration's modules. `expert`: Simple mode leaves out expert-only outputs nothing uses. */
export function deriveCards(doc: ConfigDoc, catalog: CatalogIndex, expert: boolean): ModuleCard[] {
  const linked = new Set(doc.links.map(([from]) => from));
  return [...doc.nodes]
    .sort(byCanvasPosition)
    .flatMap((node) => {
      const descriptor = catalog.get(node.type);
      if (!descriptor || FIXED_TYPES.has(node.type)) return [];
      const used = new Set(descriptor.outputs.filter((p) => linked.has(`${node.id}.${p.id}`)).map((p) => p.id));
      const shown = visiblePorts(descriptor.outputs, used, expert, catalog.effectiveParams(node));
      const card = cardFor(node, { ...descriptor, outputs: shown }, descriptor, catalog);
      return card ? [card] : [];
    });
}

/** Top to bottom, then left to right, as the modules sit on the canvas. */
function byCanvasPosition(a: ConfigNode, b: ConfigNode): number {
  const ay = a.ui?.y ?? 0;
  const by = b.ui?.y ?? 0;
  return ay === by ? (a.ui?.x ?? 0) - (b.ui?.x ?? 0) : ay - by;
}

/** `shown` has the outputs of this mode; composites draw from all of them (the touchpad needs its mask). */
function cardFor(node: ConfigNode, shown: NodeTypeDescriptor, descriptor: NodeTypeDescriptor, catalog: CatalogIndex): ModuleCard | null {
  const composite = compositeFor(node, descriptor);
  const ports = composite ? [] : portItems(node, shown);
  if (!composite && ports.length === 0) return null;
  return {
    node: node.id,
    title: catalog.title(node),
    type: node.type,
    address: addressOf(node, descriptor, catalog),
    size: WIDE_COMPOSITES.has(composite?.widget) || ports.length > 2 || hasSlider(composite, descriptor) ? 2 : 1,
    composite,
    ports,
  };
}

/** Composites that need the room of two columns: the display mirror and the chart. */
const WIDE_COMPOSITES = new Set<CompositeWidget | undefined>(['display', 'chart']);

/** A dashboard slider gets a wide card, so it is easy to drag. */
function hasSlider(composite: Composite | null, descriptor: NodeTypeDescriptor): boolean {
  return composite?.widget === 'control' && descriptor.params.some((p) => p.setting && p.range_from);
}

function compositeFor(node: ConfigNode, descriptor: NodeTypeDescriptor): Composite | null {
  const hint = descriptor.dashboard;
  if (!hint || !(COMPOSITE_WIDGETS as readonly string[]).includes(hint.widget)) return null;
  const ports: Record<string, string> = {};
  const descs: Record<string, PortDesc> = {};
  for (const [role, portId] of Object.entries(hint.ports ?? {})) {
    const desc = descriptor.outputs.find((p) => p.id === portId) ?? descriptor.inputs.find((p) => p.id === portId);
    if (!desc) continue;
    ports[role] = `${node.id}.${portId}`;
    descs[role] = desc;
  }
  return { widget: hint.widget as CompositeWidget, ports, descs };
}

/**
 * Drivers show every output (default widget `value`); native nodes only the outputs that carry a hint, so logic and
 * math nodes stay off the dashboard. Pulse outputs are skipped unless hinted: a 1-tick pulse is invisible anyway.
 */
function portItems(node: ConfigNode, descriptor: NodeTypeDescriptor): PortItem[] {
  const isDriver = descriptor.source === 'driver';
  return descriptor.outputs
    .filter((port) => (port.widget ? true : isDriver && !port.pulse))
    .map((port) => ({ key: `${node.id}.${port.id}`, port, widget: widgetOf(port) }));
}

/** Unknown hints fall back to `value`, so drivers written for a newer app still show. */
export function widgetOf(port: PortDesc): PortWidget {
  const hint = port.widget;
  if (hint && (PORT_WIDGETS as readonly string[]).includes(hint)) return hint as PortWidget;
  if (!hint && port.type === 'bool') return 'toggle';
  if (!hint && port.type === 'color') return 'color';
  return 'value';
}

function addressOf(node: ConfigNode, descriptor: NodeTypeDescriptor, catalog: CatalogIndex): string | null {
  if (descriptor.source !== 'driver') return null;
  const addr = parseAddr(catalog.effectiveParams(node).addr);
  return Number.isFinite(addr) ? formatAddr(addr) : null;
}
