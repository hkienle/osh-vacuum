/** Port references ("node.port") and the type rules of links (PLAN §4.1). */
import type { ParamValue, PortNames, PortType, ShowIf } from '../protocol/messages';

export interface PortRef {
  node: string;
  port: string;
}

/** "speed.value" → { node: "speed", port: "value" }. Returns null for malformed references. */
export function parsePortRef(text: string): PortRef | null {
  const dot = text.indexOf('.');
  if (dot <= 0 || dot === text.length - 1) return null;
  return { node: text.slice(0, dot), port: text.slice(dot + 1) };
}

export function formatPortRef(ref: PortRef): string {
  return `${ref.node}.${ref.port}`;
}

/** Implicit conversions allowed on a link, in addition to equal types. */
const CONVERSIONS: Record<PortType, PortType[]> = {
  num: ['bool', 'text'],
  bool: ['num', 'text'],
  color: [],
  text: [],
};

/** Whether an output of type `from` may feed an input of type `to`. */
export function typesCompatible(from: PortType, to: PortType): boolean {
  return from === to || CONVERSIONS[from].includes(to);
}

interface ShownPort {
  id: string;
  name?: string;
  expert?: boolean | undefined;
  show_if?: ShowIf | undefined;
  names?: PortNames | undefined;
}

/** Whether a port's `show_if` holds for the node's parameter values. */
export function portShown(port: Pick<ShownPort, 'show_if'>, values: Record<string, ParamValue>): boolean {
  const showIf = port.show_if;
  if (!showIf) return true;
  const actual = values[showIf.param];
  return Array.isArray(showIf.is) ? showIf.is.some((v) => v === actual) : showIf.is === actual;
}

/** A port's name for the node's parameter values (`names`: a display slot is "Value" on one screen, "Label" on another). */
export function portName(port: { name: string; names?: PortNames | undefined }, values: Record<string, ParamValue>): string {
  if (!port.names) return port.name;
  return port.names.by[String(values[port.names.param])] ?? port.name;
}

/**
 * The ports a mode shows: everything in Expert; in Simple, expert-only ports only while a link uses them. With the
 * node's parameter values, also only those whose `show_if` holds (or that a link uses), named by `names`.
 */
export function visiblePorts<P extends ShownPort>(
  ports: readonly P[],
  linked: ReadonlySet<string>,
  expert: boolean,
  values?: Record<string, ParamValue>,
): P[] {
  const shown = ports.filter((p) => (expert || !p.expert || linked.has(p.id)) && (!values || linked.has(p.id) || portShown(p, values)));
  if (!values) return shown;
  return shown.map((p) => {
    const name = p.names?.by[String(values[p.names.param])];
    return name === undefined || name === p.name ? p : { ...p, name };
  });
}

/** The first port that passes `fits`, preferring ones meant for everyone over expert-only ones. */
export function firstFitting<P extends { expert?: boolean | undefined }>(ports: readonly P[], fits: (port: P) => boolean): P | undefined {
  return ports.find((p) => !p.expert && fits(p)) ?? ports.find(fits);
}
