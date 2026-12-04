/**
 * Lookups over the node type catalog the device reports (PLAN §4.5).
 *
 * The device is the source of truth for which node types exist and what their ports and parameters are. This module
 * only indexes that list and answers questions about it; it never invents node types.
 */
import type { ConfigNode, NodeCategory, NodeTypeDescriptor, ParamDesc, ParamValue, PortDesc } from '../protocol/messages';

/** Palette order and labels of the categories (PLAN §4.5). */
export const CATEGORIES: { id: NodeCategory; label: string }[] = [
  { id: 'input', label: 'Inputs' },
  { id: 'output', label: 'Outputs' },
  { id: 'device', label: 'Qwiic devices' },
  { id: 'logic', label: 'Logic' },
  { id: 'math', label: 'Math' },
  { id: 'time', label: 'Time' },
  { id: 'color_text', label: 'Color & Text' },
  { id: 'constant', label: 'Constants' },
];

/** The device's hardware profile (proposal §5.4): values of `hardware` parameters, keyed "<type>.<param>". */
export type HardwareProfile = Record<string, ParamValue>;

export class CatalogIndex {
  private readonly byType = new Map<string, NodeTypeDescriptor>();

  /**
   * `hardware` is the device's hardware profile: a module that does not set a hardware parameter itself runs with the
   * profile's value, so it counts as that parameter's default here (resources, validation, Settings, the inspector).
   */
  constructor(
    readonly descriptors: readonly NodeTypeDescriptor[],
    readonly hardware: HardwareProfile = {},
  ) {
    for (const descriptor of descriptors) this.byType.set(descriptor.type, descriptor);
  }

  static empty(): CatalogIndex {
    return new CatalogIndex([]);
  }

  /** The same catalog with another hardware profile. */
  withHardware(hardware: HardwareProfile): CatalogIndex {
    return new CatalogIndex(this.descriptors, hardware);
  }

  /** The profile's value of a hardware parameter, or undefined (none stored, or no hardware parameter). */
  hardwareValue(type: string, paramId: string): ParamValue | undefined {
    return this.param(type, paramId)?.hardware ? this.hardware[`${type}.${paramId}`] : undefined;
  }

  /** Hardware parameters of a type (motor signal, LED count …), in descriptor order. */
  hardwareParams(type: string): ParamDesc[] {
    return (this.get(type)?.params ?? []).filter((p) => p.hardware);
  }

  get size(): number {
    return this.byType.size;
  }

  get(type: string): NodeTypeDescriptor | undefined {
    return this.byType.get(type);
  }

  has(type: string): boolean {
    return this.byType.has(type);
  }

  /**
   * The node type of a Qwiic device by its driver id, as scan matches and the simulator name it: a driver file
   * "sht40" is the type "drv:sht40"; a native type for a Qwiic device ("is31fl3741") is its own type.
   */
  driver(id: string): NodeTypeDescriptor | undefined {
    if (id.startsWith('drv:')) return this.get(id);
    const native = this.get(id);
    return this.get(`drv:${id}`) ?? (native?.driver ? native : undefined);
  }

  /** Every type that talks to a Qwiic device (driver files and native types), in catalog order. */
  get qwiicTypes(): NodeTypeDescriptor[] {
    return this.descriptors.filter((d) => d.driver);
  }

  /** Descriptors of one category, in catalog order, optionally hiding expert-only types. */
  inCategory(category: NodeCategory, expert: boolean): NodeTypeDescriptor[] {
    return this.descriptors.filter((d) => d.category === category && (expert || !d.expert));
  }

  input(type: string, portId: string): PortDesc | undefined {
    return this.get(type)?.inputs.find((p) => p.id === portId);
  }

  output(type: string, portId: string): PortDesc | undefined {
    return this.get(type)?.outputs.find((p) => p.id === portId);
  }

  param(type: string, paramId: string): ParamDesc | undefined {
    return this.get(type)?.params.find((p) => p.id === paramId);
  }

  /** Default value of every parameter of a type: the hardware profile's for hardware parameters, else the descriptor's. */
  defaults(type: string): Record<string, ParamValue> {
    const out: Record<string, ParamValue> = {};
    for (const param of this.get(type)?.params ?? []) {
      const value = this.hardwareValue(type, param.id) ?? param.default;
      if (value !== undefined) out[param.id] = value;
    }
    return out;
  }

  /** Parameter values of a node: its stored values over the type's defaults. */
  effectiveParams(node: Pick<ConfigNode, 'type' | 'params'>): Record<string, ParamValue> {
    return { ...this.defaults(node.type), ...(node.params ?? {}) };
  }

  /** Hardware resources a node claims, with `{param}` placeholders filled in ("btn:trig", "led:0+10"). */
  resources(node: Pick<ConfigNode, 'type' | 'params'>): string[] {
    const values = this.effectiveParams(node);
    return (this.get(node.type)?.resources ?? []).map((template) => expandResource(template, values));
  }

  /** Display title of a node: its label, else the type's name with the hardware it picks ("Button · TRIG"), else its id. */
  title(node: Pick<ConfigNode, 'id' | 'type' | 'ui' | 'params'>): string {
    const descriptor = this.get(node.type);
    return descriptor ? nodeTitle(node, descriptor) : (node.ui?.label ?? node.id);
  }

  /** Driver node types whose I2C address list contains `addr` (for "On the bus"). */
  driversForAddress(addr: number): NodeTypeDescriptor[] {
    return this.descriptors.filter((d) => d.driver?.i2c.addr.some((a) => parseAddr(a) === addr));
  }
}

/**
 * Title of a node: its label, else the type's name followed by the hardware a choice parameter picks, when the
 * node's resources name that parameter ("Button · TRIG", since a button claims "btn:{button}"). Expert and address
 * parameters stay out: the title is for everyone.
 */
export function nodeTitle(node: Pick<ConfigNode, 'type' | 'ui' | 'params'>, descriptor: NodeTypeDescriptor): string {
  if (node.ui?.label) return node.ui.label;
  const named = new Set((descriptor.resources ?? []).flatMap((t) => [...t.matchAll(/\{(\w+)\}/g)].map((m) => m[1])));
  const picked = descriptor.params
    .filter((p) => named.has(p.id) && p.type === 'enum' && !p.expert)
    .map((p) => p.options?.find((o) => o.v === (node.params?.[p.id] ?? p.default))?.label)
    .filter((label): label is string => Boolean(label));
  return [descriptor.name, ...picked].join(' · ');
}

/** Substitutes `{param}` placeholders in a resource template; addresses become decimal numbers. */
export function expandResource(template: string, values: Record<string, ParamValue>): string {
  return template.replace(/\{(\w+)\}/g, (_, key: string) => {
    const value = values[key];
    if (key === 'addr') return String(parseAddr(value));
    return value === undefined || value === null ? 'none' : String(value);
  });
}

/** Accepts "0x44", "68" or 68 and returns the number, NaN when unparseable. */
export function parseAddr(value: unknown): number {
  if (typeof value === 'number') return value;
  const text = String(value ?? '').trim();
  return /^0x/i.test(text) ? parseInt(text, 16) : parseInt(text, 10);
}

/** 0x44 → "0x44". */
export function formatAddr(addr: number): string {
  return '0x' + addr.toString(16).toUpperCase().padStart(2, '0');
}

/** Whether a parameter is visible given the node's other parameter values (`show_if`). */
export function paramVisible(param: ParamDesc, values: Record<string, ParamValue>): boolean {
  if (!param.show_if) return true;
  const actual = values[param.show_if.param];
  const expected = param.show_if.is;
  return Array.isArray(expected) ? expected.some((v) => v === actual) : expected === actual;
}
