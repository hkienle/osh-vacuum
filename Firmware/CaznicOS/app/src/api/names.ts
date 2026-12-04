/**
 * Plain names for activity lines in Simple mode: module titles, port and parameter names and option labels instead
 * of ids. Built from the app state before and after a command, so removed modules and configurations still have a
 * name.
 */
import type { CatalogIndex } from '../model/catalog';
import { parsePortRef } from '../model/ports';
import type { ConfigDoc, ConfigListItem, ConfigNode, ParamDesc, PortDesc } from '../protocol/messages';

export interface Names {
  /** "motor" → "Motor" (its title on the canvas). */
  module(id: string): string;
  /** Several modules, at most three by name: "Motor, Speed levels and 2 more". */
  modules(ids: readonly string[]): string;
  /** "motor.max_speed" or "speed.value" → "Motor › Maximum speed". */
  ref(ref: string): string;
  /** A value as the inspector shows it: option label, on/off, number with unit. */
  value(ref: string, value: unknown): string;
  /** "drv:sht40" → "Temperature & humidity". */
  type(type: string): string;
  /** A stored configuration by id → its name in quotes. */
  config(id: string): string;
}

export interface NamesSource {
  docs: readonly ConfigDoc[];
  configs: readonly ConfigListItem[];
  catalog: CatalogIndex;
}

const MAX_LISTED = 3;

export function namesFor({ docs, configs, catalog }: NamesSource): Names {
  const nodeOf = (id: string): ConfigNode | undefined => {
    for (const doc of docs) {
      const node = doc.nodes.find((n) => n.id === id);
      if (node) return node;
    }
    return undefined;
  };
  const module = (id: string) => {
    const node = nodeOf(id);
    return node ? catalog.title(node) : id;
  };
  /** The parameter or port a reference names (parameters first: settings keys use parameter ids). */
  const target = (text: string): { node: string; desc: ParamDesc | PortDesc | undefined } | null => {
    const ref = parsePortRef(text);
    if (!ref) return null;
    const node = nodeOf(ref.node);
    const desc = node
      ? (catalog.param(node.type, ref.port) ?? catalog.output(node.type, ref.port) ?? catalog.input(node.type, ref.port))
      : undefined;
    return { node: ref.node, desc };
  };
  return {
    module,
    modules(ids) {
      const named = ids.slice(0, MAX_LISTED).map(module);
      const rest = ids.length - named.length;
      if (rest > 0) return `${named.join(', ')} and ${rest} more`;
      return named.length > 1 ? `${named.slice(0, -1).join(', ')} and ${named.at(-1)}` : (named[0] ?? '');
    },
    ref(text) {
      const found = target(text);
      if (!found) return text;
      return found.desc ? `${module(found.node)} › ${found.desc.name}` : module(found.node);
    },
    value(text, value) {
      const desc = target(text)?.desc;
      return formatValue(value, desc);
    },
    type(type) {
      return catalog.get(type)?.name ?? type.replace(/^drv:/, '');
    },
    config(id) {
      const name = configs.find((c) => c.id === id)?.name;
      return `"${name ?? id}"`;
    },
  };
}

/** A parameter or port value as people read it: option label, on/off, "30 / 60 / 100 %", number with unit. */
export function formatValue(value: unknown, desc: ParamDesc | PortDesc | undefined): string {
  const options = (desc as Partial<ParamDesc> | undefined)?.options; // ports have none
  const option = options?.find((o) => o.v === value);
  if (option) return option.label;
  if (typeof value === 'boolean') return value ? 'on' : 'off';
  if (Array.isArray(value)) return value.join(' / ') + (desc?.unit ? ` ${desc.unit}` : '');
  if (typeof value === 'number') return desc?.unit ? `${value} ${desc.unit}` : String(value);
  if (value === null || value === undefined) return '–';
  return String(value);
}
