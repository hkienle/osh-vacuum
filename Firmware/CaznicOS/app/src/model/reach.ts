/**
 * What a driver or a configuration can move or command (proposal §2.5), for the install dialog, the arm switch and its
 * dialog. Actuators say what they move ("the relays"); the device sends their safe bytes and holds them whenever the
 * outputs are held. A driver on J40 that sends bytes counts as "can command the attached device", whatever it says it
 * is: the dialogs name it and never call it sandboxed. A code package with a bus always counts so, on Qwiic too: its
 * code is opaque, so nothing can tell what it sends (M23 contract §2.9).
 */
import { driverBus, formatAddr, parseAddr, type CatalogIndex } from './catalog';
import type { ConfigNode, NodeTypeDescriptor } from '../protocol/messages';

/** Ops that send bytes (the firmware's `commands` flag counts the same ones on SPI and UART). */
const SENDING_OPS = ['w', 'tx', 'x', 'writes', 'fb', 'fb_pages'];

/** What a driver file can do, read from its JSON (before it is installed). */
export interface DriverReach {
  /** An actuator: what it moves. */
  moves?: string;
  /** It sends bytes to its module (on J40, or any code package with a bus), so it can command whatever is attached. */
  commands: boolean;
  /** Where its module is; "none" for code logic. */
  bus?: 'i2c' | 'spi' | 'uart' | 'none';
  /** A code package: it runs its own code. */
  code?: true;
  /** A code package on Qwiic: the I2C addresses it may talk to ("0x40"). */
  addr?: string[];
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
  if (raw.code && typeof raw.code === 'object') {
    const i2c = raw.i2c as { addr?: unknown } | undefined;
    const addr = bus === 'i2c' && Array.isArray(i2c?.addr) ? i2c.addr.map((a) => formatAddr(parseAddr(a))) : [];
    return { ...(moves ? { moves } : {}), commands: bus !== undefined, bus: bus ?? 'none', code: true, ...(addr.length ? { addr } : {}) };
  }
  const { tests: _tests, actuator: _actuator, ...rest } = raw;
  return { ...(moves ? { moves } : {}), commands: (bus === 'spi' || bus === 'uart') && sends(rest), ...(bus ? { bus } : {}) };
}

/** "a", "a and b", "a, b and c". */
export function joinAnd(items: readonly string[]): string {
  return joinWith(items, 'and');
}

/** "a", "a or b", "a, b or c". */
export function joinOr(items: readonly string[]): string {
  return joinWith(items, 'or');
}

function joinWith(items: readonly string[], word: string): string {
  if (items.length <= 1) return items[0] ?? '';
  return `${items.slice(0, -1).join(', ')} ${word} ${items[items.length - 1]}`;
}

/** Where a module that sends commands is plugged in, for people. */
export type CommandsOn = 'Qwiic' | 'J40';

/** What arming lets move in a configuration, and which modules send commands regardless. */
export interface ConfigReach {
  moves: string[];
  commands: string[];
  /** Where those modules are, each once ("Qwiic" for code drivers on I2C, "J40" for SPI and UART). */
  commandsOn: CommandsOn[];
}

/**
 * A module that arming lets move, or that commands its module whatever the arm says, beyond the motor and the brush:
 * what the arm question names, and what a preview may not add to an armed device unasked.
 */
export function reachesBeyond(descriptor: NodeTypeDescriptor | undefined): boolean {
  const driver = descriptor?.driver;
  return Boolean(driver?.actuator?.moves || (driver?.commands && !driver.display));
}

export function configReach(nodes: readonly ConfigNode[], catalog: CatalogIndex): ConfigReach {
  const moves: string[] = [];
  const commands: string[] = [];
  const commandsOn: CommandsOn[] = [];
  const add = <T extends string>(list: T[], item: T) => {
    if (!list.includes(item)) list.push(item);
  };
  for (const node of nodes) {
    const d: NodeTypeDescriptor | undefined = catalog.get(node.type);
    if (!d) continue;
    if (d.resources.includes('motor')) add(moves, 'the motor');
    if (d.resources.includes('brush')) add(moves, 'the brush');
    if (d.driver?.actuator?.moves) add(moves, d.driver.actuator.moves);
    else if (d.driver?.commands && !d.driver.display) {
      // a panel is not news
      add(commands, catalog.title(node));
      add(commandsOn, driverBus(d.driver) === 'i2c' ? 'Qwiic' : 'J40');
    }
  }
  return { moves, commands, commandsOn };
}

/** "Arming lets the motor, the brush and the relays move." */
export function armSentence(reach: ConfigReach): string {
  return reach.moves.length ? `Arming lets ${joinAnd(reach.moves)} move.` : 'Nothing in this configuration moves.';
}

/** The sentence about modules the switch does not hold (on J40, or code drivers on Qwiic), or "". */
export function commandsSentence(reach: ConfigReach): string {
  if (!reach.commands.length) return '';
  const one = reach.commands.length === 1;
  const where = joinAnd(reach.commandsOn.length ? reach.commandsOn : ['J40']);
  return `${joinAnd(reach.commands)} ${one ? 'sends' : 'send'} commands to ${one ? 'its module' : 'their modules'} on ${where} whether armed or not.`;
}
