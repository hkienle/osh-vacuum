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

/** The ports a mode shows: everything in Expert; in Simple, expert-only ports only while a link uses them. */
export function visiblePorts<P extends { id: string; expert?: boolean | undefined }>(
  ports: readonly P[],
  linked: ReadonlySet<string>,
  expert: boolean,
): P[] {
  return ports.filter((p) => expert || !p.expert || linked.has(p.id));
}

/** The first port that passes `fits`, preferring ones meant for everyone over expert-only ones. */
export function firstFitting<P extends { expert?: boolean | undefined }>(ports: readonly P[], fits: (port: P) => boolean): P | undefined {
  return ports.find((p) => !p.expert && fits(p)) ?? ports.find(fits);
}
