/**
 * Which connectors the active configuration uses, and in what state they are (PLAN §7.7, §9.5 "Dashboard").
 *
 * Nodes declare hardware resources ("motor", "btn:trig", "led:0+10", "i2c:none:68", "spi:cs:io10", "uart:j40"); this
 * module maps them to places on the board. The state of a connector drives its ring: used by the configuration (ink), active right now (accent),
 * or in trouble (red).
 */
import type { ConfigDoc, NodeStatus, SysFrame } from '../../../protocol/messages';
import type { CatalogIndex } from '../../../model/catalog';
import { ONBOARD_BUTTONS, QWIIC_PORTS } from './connectors';

export interface NodeUse {
  node: string;
  title: string;
  type: string;
  /** The node's resources on this place (a J40 display claims its chip select and IO2). */
  resources: string[];
}

export type RingState = 'none' | 'used' | 'active' | 'fault';

const BUTTON_CONNECTORS: Record<string, string[]> = Object.fromEntries(
  Object.entries(ONBOARD_BUTTONS).map(([sw, { button, connector }]) => [button, [connector, sw]]),
);

/** Board places (connector or switch refs) a resource lives on. */
export function placesForResource(resource: string): string[] {
  if (resource === 'motor') return ['J20', 'J61'];
  if (resource === 'brush') return ['J22'];
  if (resource === 'ntc') return ['J53'];
  if (resource === 'battery') return ['J10'];
  if (resource.startsWith('led:')) return ['J60'];
  if (resource.startsWith('btn:')) return BUTTON_CONNECTORS[resource.slice(4)] ?? [];
  if (resource.startsWith('i2c:')) return [...QWIIC_PORTS];
  if (resource.startsWith('spi:') || resource === 'uart:j40' || resource === 'pin:io2') return ['J40'];
  return [];
}

/** Every board place used by the configuration, with the nodes that use it. */
export function boardUsage(doc: ConfigDoc, catalog: CatalogIndex): Map<string, NodeUse[]> {
  const usage = new Map<string, NodeUse[]>();
  for (const node of doc.nodes) {
    for (const resource of catalog.resources(node)) {
      for (const place of placesForResource(resource)) {
        const list = usage.get(place) ?? [];
        const use = list.find((u) => u.node === node.id);
        if (use) use.resources.push(resource);
        else list.push({ node: node.id, title: catalog.title(node), type: node.type, resources: [resource] });
        usage.set(place, list);
      }
    }
  }
  return usage;
}

/** Faults of the safety layer that point at one place on the board. */
const FAULT_PLACES: Record<string, string[]> = {
  overcurrent: ['J20'],
  power_fault: ['J20', 'J22'],
  undervoltage: ['J10'],
  overtemp: ['J53'],
  rail_3v3: [...QWIIC_PORTS, 'J40'],
  rail_5v: ['J60'],
  tacho_lost: ['J61'],
};

/** The motor counts as active from the start of its run until it has stopped. */
export const MOTOR_ACTIVE = new Set(['starting', 'running', 'stopping']);

export interface RingInputs {
  usage: Map<string, NodeUse[]>;
  status: Record<string, NodeStatus>;
  sys: SysFrame | null;
  buttons: Record<string, boolean>;
  ledsLit: boolean;
}

/** Ring state of one place. Faults win over activity, activity over plain use. */
export function ringState(place: string, input: RingInputs): RingState {
  const users = input.usage.get(place) ?? [];
  const faults = input.sys?.safety.faults ?? [];
  if (faults.some((f) => FAULT_PLACES[f]?.includes(place))) return 'fault';
  if (users.some((u) => isTroubled(input.status[u.node]))) return 'fault';
  if (isActive(place, input)) return 'active';
  return users.length > 0 || isPowering(place, input.sys) ? 'used' : 'none';
}

/** The supply in use counts as used, not as active: it is on all the time, and accent is for what changes. */
function isPowering(place: string, sys: SysFrame | null): boolean {
  if (place === 'J10') return sys?.bat?.src === 'bat';
  if (place === 'J1') return sys?.bat?.src === 'usb';
  return false;
}

function isTroubled(status: NodeStatus | undefined): boolean {
  return status?.state === 'missing' || status?.state === 'error';
}

function isActive(place: string, input: RingInputs): boolean {
  const sys = input.sys;
  switch (place) {
    case 'J20':
    case 'J61':
      return MOTOR_ACTIVE.has(sys?.motor ?? 'off');
    case 'J22':
      return Boolean(sys?.rails.brush);
    case 'J60':
      return input.ledsLit;
    default: {
      const button = buttonOfPlace(place);
      return button ? Boolean(input.buttons[button]) : false;
    }
  }
}

/** "trig" for J50 and SW50, null for every other place. */
export function buttonOfPlace(place: string): string | null {
  for (const [button, places] of Object.entries(BUTTON_CONNECTORS)) {
    if (places.includes(place)) return button;
  }
  return null;
}
