/**
 * Lookups over the node type catalog the device reports (PLAN §4.5).
 *
 * The device is the source of truth for which node types exist and what their ports and parameters are. This module
 * only indexes that list and answers questions about it; it never invents node types.
 */
import type { ConfigNode, DriverInfo, NodeCategory, NodeTypeDescriptor, ParamDesc, ParamValue, PortDesc } from '../protocol/messages';
import { portShown } from './ports';

/** Palette order and labels of the categories (PLAN §4.5). Custom blocks are code logic (M23), placed after Logic. */
export const CATEGORIES: { id: NodeCategory; label: string }[] = [
  { id: 'input', label: 'Inputs' },
  { id: 'output', label: 'Outputs' },
  { id: 'device', label: 'Devices' },
  { id: 'logic', label: 'Logic' },
  { id: 'custom', label: 'Custom blocks' },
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

  /** Every type that talks to a module on Qwiic or J40 (driver files and native types), in catalog order. */
  get moduleTypes(): NodeTypeDescriptor[] {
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
    return this.descriptors.filter((d) => d.driver?.i2c?.addr.some((a) => parseAddr(a) === addr));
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

/**
 * Substitutes `{param}` placeholders in a resource template. Addresses are written in hex, as the firmware writes them
 * and as fixed addresses in templates already are ("i2c:-1:0x44", "i2c:{mux_ch}:0x0C"), so both compare.
 */
export function expandResource(template: string, values: Record<string, ParamValue>): string {
  return template.replace(/\{(\w+)\}/g, (_, key: string) => {
    const value = values[key];
    if (key === 'addr' && !Number.isNaN(parseAddr(value))) return formatAddr(parseAddr(value));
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

export type ModuleBus = 'i2c' | 'spi' | 'uart';

/** The bus a driver's module is on: Qwiic I2C, or SPI or the UART on J40. */
export function driverBus(driver: Pick<DriverInfo, 'i2c' | 'spi' | 'uart'> | undefined): ModuleBus | undefined {
  if (driver?.spi) return 'spi';
  if (driver?.uart) return 'uart';
  return driver?.i2c ? 'i2c' : undefined;
}

/** "Qwiic", "J40 SPI" or "J40 UART": where a module is plugged in, for people. */
export function busLabel(bus: ModuleBus | undefined): string {
  return bus === 'spi' ? 'J40 SPI' : bus === 'uart' ? 'J40 UART' : 'Qwiic';
}

/** A custom block: a code package (driver or logic) that runs its own code (M23). */
export function isCodeBlock(descriptor: Pick<NodeTypeDescriptor, 'driver'> | undefined): boolean {
  return Boolean(descriptor?.driver?.code);
}

/** Code logic: a code package without a bus, which updates one step behind its inputs. */
export function isCodeLogic(descriptor: Pick<NodeTypeDescriptor, 'driver' | 'category'> | undefined): boolean {
  return isCodeBlock(descriptor) && driverBus(descriptor?.driver) === undefined;
}

/** Current a module draws from 3V3_EXT, whatever its bus. */
export function moduleCurrentMa(driver: DriverInfo | undefined): number {
  return driver?.i2c?.current_ma ?? driver?.spi?.current_ma ?? driver?.uart?.current_ma ?? 0;
}

/** Whether a parameter is visible given the node's other parameter values (`show_if`). */
export function paramVisible(param: ParamDesc, values: Record<string, ParamValue>): boolean {
  return portShown(param, values);
}

/**
 * A parameter as the node's other parameters shape it: `range_from` takes its range, step and unit from their values
 * (the dashboard slider), `labels_from` turns its number into a choice of a comma-separated list's entries (the
 * dashboard choice). Other parameters come back as they are.
 */
export function resolveParam(param: ParamDesc, values: Record<string, ParamValue>): ParamDesc {
  let out = param;
  const from = param.range_from;
  if (from) {
    const num = (id?: string) => (id && typeof values[id] === 'number' ? (values[id] as number) : undefined);
    const text = (id?: string) => (id && typeof values[id] === 'string' ? (values[id] as string) : undefined);
    out = { ...out, min: num(from.min) ?? out.min, max: num(from.max) ?? out.max, step: num(from.step) ?? out.step, unit: text(from.unit) ?? out.unit };
  }
  if (param.labels_from) {
    const labels = listItems(String(values[param.labels_from] ?? ''));
    if (labels.length > 0) out = { ...out, type: 'enum', options: labels.map((label, v) => ({ v, label: label || `Option ${v + 1}` })) };
  }
  return out;
}

/** Entries of a comma-separated list, trimmed, at most `max` (as the firmware's valueListItem). */
export function listItems(list: string, max = 8): string[] {
  const out: string[] = [];
  let rest = list;
  while (rest.length > 0 && out.length < max) {
    const comma = rest.indexOf(',');
    out.push((comma < 0 ? rest : rest.slice(0, comma)).trim());
    rest = comma < 0 ? '' : rest.slice(comma + 1);
  }
  return out;
}
