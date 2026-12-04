/**
 * Driver files on the app side: the local library (drivers the user wrote or installed from this app, kept so they can
 * be installed on another device) and the offline checker hook.
 *
 * Checking a driver never needs hardware: the simulator runs the same C loader as the firmware (PLAN §5.1), so when no
 * device is connected the check runs in the simulator core instead.
 */
import type { Platform } from '../platform';
import type { DriverCheckResult } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import { driverReach, type DriverReach } from '../model/reach';

const LIBRARY_KEY = 'drivers.library';

export interface DriverHeader extends DriverReach {
  id: string;
  version: string;
  name: string;
}

/** Reads id, version and name from driver JSON text; throws `invalid_driver` when they are missing. */
export function driverHeader(text: string): DriverHeader {
  let raw: unknown;
  try {
    raw = JSON.parse(text);
  } catch (error) {
    throw new AppError('invalid_driver', `Not valid JSON: ${(error as Error).message}`);
  }
  const obj = raw as Record<string, unknown>;
  if (typeof obj?.id !== 'string' || typeof obj.version !== 'string') {
    throw new AppError('invalid_driver', 'A driver needs "id" and "version" at the top level');
  }
  return { id: obj.id, version: obj.version, name: typeof obj.name === 'string' ? obj.name : obj.id, ...driverReach(obj) };
}

/**
 * What the install dialog says about a driver that moves or commands something (proposal §2.5), or null when it only
 * reads. Never "sandboxed": the host holds an actuator, it does not contain it.
 */
export function reachText(header: DriverHeader): string | null {
  const parts: string[] = [];
  if (header.moves) {
    parts.push(
      `${header.name} moves ${header.moves}. The device sends its safe bytes and holds it on STOP, a fault, an unarmed preview, the device menu and before sleep. That is best effort: it cannot make the module obey, and the current limits do not see a module with its own supply.`,
    );
  }
  if (header.commands) {
    parts.push(`It sends commands to the module on J40 (${header.bus === 'spi' ? 'SPI' : 'UART'}), so it can command whatever is attached there.`);
  }
  return parts.length ? parts.join(' ') : null;
}

/** Driver texts the user installed from this app, by id. */
export async function readLibrary(platform: Platform): Promise<Record<string, string>> {
  return (await platform.prefs.get<Record<string, string>>(LIBRARY_KEY)) ?? {};
}

export async function addToLibrary(platform: Platform, text: string): Promise<DriverHeader> {
  const header = driverHeader(text);
  const library = await readLibrary(platform);
  await platform.prefs.set(LIBRARY_KEY, { ...library, [header.id]: text });
  return header;
}

export async function removeFromLibrary(platform: Platform, id: string): Promise<void> {
  const { [id]: _removed, ...rest } = await readLibrary(platform);
  await platform.prefs.set(LIBRARY_KEY, rest);
}

// ---------------------------------------------------------------------------------------------------------------------
// Offline checking

export type DriverChecker = (text: string) => Promise<DriverCheckResult>;

let offlineChecker: DriverChecker | null = null;

/** Registered by the simulator package once its core is available. */
export function setOfflineDriverChecker(checker: DriverChecker | null): void {
  offlineChecker = checker;
}

export function getOfflineDriverChecker(): DriverChecker | null {
  return offlineChecker;
}
