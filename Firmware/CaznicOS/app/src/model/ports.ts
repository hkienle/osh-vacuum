/** Port references ("node.port") and the type rules of links (PLAN §4.1). */
import type { PortType } from '../protocol/messages';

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
