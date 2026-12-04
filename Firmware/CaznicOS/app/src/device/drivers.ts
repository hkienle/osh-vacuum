/**
 * Driver files on the app side: the local library (drivers the user wrote or installed from this app, kept so they can
 * be installed on another device) and the offline checker hook. Code packages are kept as their bundle text (.czpkg),
 * so the library also holds their sources (M23 contract §3 D).
 *
 * Checking a driver never needs hardware: the simulator runs the same C loader as the firmware (PLAN §5.1), so when no
 * device is connected the check runs in the simulator core instead.
 */
import type { Platform } from '../platform';
import type { DriverCheckResult } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import { driverReach, joinOr, type DriverReach } from '../model/reach';
import { isBundleText, manifestObject, packageHeader, parseBundle, readBundle, type PackageBundle } from './package';

const LIBRARY_KEY = 'drivers.library';

export interface DriverHeader extends DriverReach {
  id: string;
  version: string;
  name: string;
  /** A code package from a bundle: its module's size and SHA-256. */
  package?: { bytes: number; sha256: string };
}

/**
 * Reads id, version and name from driver JSON text or a package bundle (.czpkg); throws `invalid_driver` when they
 * are missing or the bundle breaks a rule. A bundle's module hash is not checked here (`readBundle` does).
 */
export function driverHeader(text: string): DriverHeader {
  if (isBundleText(text)) {
    const bundle = parseBundle(text);
    const header = packageHeader(bundle);
    if (!header.version) throw new AppError('invalid_driver', 'A package needs "version" in its manifest');
    return { id: header.id, version: header.version, name: header.name, ...driverReach(manifestObject(bundle.manifest)), package: { bytes: header.bytes, sha256: header.sha256 } };
  }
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

/** "them" for what moves in the plural ("the relays"), else "it". */
function pronoun(moves: string): 'it' | 'them' {
  return /[^s]s$/i.test(moves.trim()) ? 'them' : 'it';
}

/**
 * What the install dialog says about a driver that moves or commands something (proposal §2.5), or null when it only
 * reads. A code package always says what its code can reach. Never "sandboxed": the host holds an actuator and limits
 * code, it does not contain what the code sends. `expert` names safe bytes and I2C addresses; Simple mode says what
 * they do.
 */
export function reachText(header: DriverHeader, expert = true): string | null {
  const parts: string[] = [];
  if (header.moves) {
    const them = pronoun(header.moves);
    const held = expert
      ? `The device sends its safe bytes and holds ${them} on STOP, a fault, an unarmed preview, the device menu and before sleep.`
      : `On STOP, a fault, an unarmed preview, the device menu and before sleep the device puts ${them} back into ${them === 'them' ? 'their' : 'its'} safe state and holds ${them} there.`;
    parts.push(
      `${header.name} moves ${header.moves}. ${held} That is best effort: it cannot make the module obey, and the current limits do not see a module with its own supply.`,
    );
  }
  if (header.code) {
    parts.push(codeSentence(header, expert));
    if (header.moves) {
      parts.push(`If its code fails or runs too long, the device stops its traffic and ${expert ? 'sends the safe bytes' : 'puts what it moves back into its safe state'}.`);
    }
  } else if (header.commands) {
    parts.push(`It sends commands to the module on J40 (${header.bus === 'spi' ? 'SPI' : 'UART'}), so it can command whatever is attached there.`);
  }
  return parts.length ? parts.join(' ') : null;
}

/** What a code package's code can reach, by its bus (M23 contract §3 D, install dialog wording). */
function codeSentence(header: DriverHeader, expert: boolean): string {
  const name = header.name;
  switch (header.bus) {
    case 'i2c':
      return expert
        ? `${name} runs its own code and can command the module at I2C address ${joinOr(header.addr ?? [])} on Qwiic: it decides itself what it sends there.`
        : `${name} runs its own code and can command any module on the Qwiic connector: it decides itself what it sends there.`;
    case 'spi':
    case 'uart':
      return `${name} runs its own code and can command the module on J40 (${header.bus.toUpperCase()}): it decides itself what it sends there.`;
    default:
      return `${name} runs its own code. It only reads its inputs and sets its outputs, within a fixed memory and time limit per step.`;
  }
}

/** Driver texts the user installed from this app, by id: driver JSON, or a package's bundle text. */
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

/** The library's package with this id, checked (module hash included), or null when it has none or a plain driver. */
export async function libraryPackage(platform: Platform, id: string): Promise<PackageBundle | null> {
  const text = (await readLibrary(platform))[id];
  return text && isBundleText(text) ? readBundle(text) : null;
}

/**
 * The library's package whose module has this SHA-256: the sources of exactly what a device runs. Null when this
 * computer does not have them (the package came from elsewhere, or was built again since).
 */
export async function libraryPackageBySha(platform: Platform, id: string, sha256: string): Promise<PackageBundle | null> {
  const bundle = await libraryPackage(platform, id).catch(() => null);
  return bundle && bundle.sha256 === sha256 ? bundle : null;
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
