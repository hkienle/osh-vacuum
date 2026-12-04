/**
 * What a driver or a configuration can move or command (proposal §2.5), for the install dialog, the arm switch and its
 * dialog. Actuators say what they move ("the relays"); the device sends their safe bytes and holds them whenever the
 * outputs are held. A driver on J40 that sends bytes counts as "can command the attached device", whatever it says it
 * is: the dialogs name it and never call it sandboxed.
 */
import type { CatalogIndex } from './catalog';
import type { ConfigNode, NodeTypeDescriptor } from '../protocol/messages';

/** Ops that send bytes (the firmware's `commands` flag counts the same ones on SPI and UART). */
const SENDING_OPS = ['w', 'tx', 'x', 'writes', 'fb', 'fb_pages'];

/** What a driver file can do, read from its JSON (before it is installed). */
export interface DriverReach {
  /** An actuator: what it moves. */
  moves?: string;
  /** It sends bytes to a module on J40, so it can command whatever is attached there. */
  commands: boolean;
  bus?: 'i2c' | 'spi' | 'uart';
}

function sends(value: unknown): boolean {
  if (Array.isArray(value)) return value.some(sends);
  if (!value || typeof value !== 'object') return false;
  return Object.entries(value).some(([key, v]) => SENDING_OPS.includes(key) || (key !== 'tests' && key !== 'actuator' && sends(v)));
}

export function driverReach(raw: Record<string, unknown>): DriverReach {
  const bus = raw.spi ? 'spi' : raw.uart ? 'uart' : raw.i2c ? 'i2c' : undefined;
  const actuator = raw.actuator as { moves?: unknown } | undefined;
  const moves = typeof actuator?.moves === 'string' ? actuator.moves : undefined;
  const { tests: _tests, actuator: _actuator, ...rest } = raw;
  return { ...(moves ? { moves } : {}), commands: (bus === 'spi' || bus === 'uart') && sends(rest), ...(bus ? { bus } : {}) };
}

/** "a", "a and b", "a, b and c". */
export function joinAnd(items: readonly string[]): string {
  if (items.length <= 1) return items[0] ?? '';
  return `${items.slice(0, -1).join(', ')} and ${items[items.length - 1]}`;
}

/** What arming lets move in a configuration, and which modules talk to J40 regardless. */
export interface ConfigReach {
  moves: string[];
  commands: string[];
}

export function configReach(nodes: readonly ConfigNode[], catalog: CatalogIndex): ConfigReach {
  const moves: string[] = [];
  const commands: string[] = [];
  const add = (list: string[], item: string) => {
    if (!list.includes(item)) list.push(item);
  };
  for (const node of nodes) {
    const d: NodeTypeDescriptor | undefined = catalog.get(node.type);
    if (!d) continue;
    if (d.resources.includes('motor')) add(moves, 'the motor');
    if (d.resources.includes('brush')) add(moves, 'the brush');
    if (d.driver?.actuator?.moves) add(moves, d.driver.actuator.moves);
    else if (d.driver?.commands && !d.driver.display) add(commands, catalog.title(node));  // a panel is not news
  }
  return { moves, commands };
}

/** "Arming lets the motor, the brush and the relays move." */
export function armSentence(reach: ConfigReach): string {
  return reach.moves.length ? `Arming lets ${joinAnd(reach.moves)} move.` : 'Nothing in this configuration moves.';
}

/** The sentence about modules on J40 the switch does not hold, or "". */
export function commandsSentence(reach: ConfigReach): string {
  if (!reach.commands.length) return '';
  const one = reach.commands.length === 1;
  return `${joinAnd(reach.commands)} ${one ? 'sends' : 'send'} commands to ${one ? 'its module' : 'their modules'} on J40 whether armed or not.`;
}
