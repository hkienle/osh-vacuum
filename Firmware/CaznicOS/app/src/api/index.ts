/**
 * The App API entry point: builds the registry with every command group and gives the UI typed calls.
 *
 *   await run('graph.connect', { from: 'speed.value', to: 'leds.level' });
 *
 * The desktop shell's MCP host uses `getRegistry().manifest()` and `getRegistry().execute(name, input, 'ai')`.
 */
import type { z } from 'zod';
import type { Platform } from '../platform';
import { Registry, type CommandDef } from './registry';
import { connectionCommands } from './commands/connection';
import { deviceCommands } from './commands/device';
import { catalogCommands } from './commands/catalog';
import { configCommands } from './commands/configs';
import { graphCommands } from './commands/graph';
import { settingsCommands } from './commands/settings';
import { liveCommands } from './commands/live';
import { i2cCommands } from './commands/i2c';
import { j40Commands } from './commands/j40';
import { driverCommands } from './commands/drivers';
import { firmwareCommands } from './commands/firmware';
import { simulatorCommands } from './commands/simulator';
import { uiCommands } from './commands/ui';
import { toAppError } from '../protocol/errors';
import { toast } from '../state/toast';
import type { ActivitySource } from '../state/store';

const GROUPS = [
  uiCommands,
  connectionCommands,
  deviceCommands,
  catalogCommands,
  configCommands,
  graphCommands,
  settingsCommands,
  liveCommands,
  i2cCommands,
  j40Commands,
  driverCommands,
  firmwareCommands,
  simulatorCommands,
] as const;

type ValuesOf<T> = T extends unknown ? T[keyof T] : never;
type AnyCommand = ValuesOf<(typeof GROUPS)[number]>;
type ByName = { [C in AnyCommand as C['name']]: C };

export type CommandName = keyof ByName;
export type InputOf<N extends CommandName> = z.input<ByName[N]['input']>;
export type OutputOf<N extends CommandName> = ByName[N] extends CommandDef<z.ZodType, infer O, string> ? O : never;

let registry: Registry | null = null;

/** Creates the registry for this app instance. Called once by `mountApp`. */
export function initApi(platform: Platform): Registry {
  registry = new Registry(platform);
  for (const group of GROUPS) registry.register(group as unknown as Record<string, CommandDef>);
  return registry;
}

export function getRegistry(): Registry {
  if (!registry) throw new Error('App API used before initApi()');
  return registry;
}

/** Runs a command; errors are thrown (as AppError). */
export function run<N extends CommandName>(name: N, input: InputOf<N>, source: ActivitySource = 'you'): Promise<OutputOf<N>> {
  return getRegistry().execute(name, input, source) as Promise<OutputOf<N>>;
}

/** Runs a command from a click: errors become an error toast instead of being thrown. Returns undefined on error. */
export async function act<N extends CommandName>(name: N, input: InputOf<N>): Promise<OutputOf<N> | undefined> {
  try {
    return await run(name, input);
  } catch (error) {
    const appError = toAppError(error);
    if (appError.code !== 'cancelled') toast({ kind: 'error', title: appError.message, ...(appError.hint ? { detail: appError.hint } : {}) });
    return undefined;
  }
}
