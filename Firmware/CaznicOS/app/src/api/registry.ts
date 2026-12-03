/**
 * The App API: the single typed command registry (PLAN §7.5).
 *
 * Every change to the app — from a click, a keyboard shortcut or an MCP tool call — is a command executed here. That
 * gives one code path for UI and AI, one activity log, one place for input validation, and an MCP tool list that is
 * generated from the same definitions and therefore cannot drift from what the UI can do.
 */
import { z } from 'zod';
import type { Platform } from '../platform';
import { AppError, toAppError } from '../protocol/errors';
import { getState, useStore, type ActivityEntry, type ActivitySource } from '../state/store';
import { getSession } from '../device/session';
import { noteAiEdit } from './edit';

/** What a command needs before it can run. */
export type Needs = 'none' | 'device' | 'control';

export interface CommandContext {
  source: ActivitySource;
  platform: Platform;
}

export interface CommandDef<I extends z.ZodType = z.ZodType, O = unknown, N extends string = string> {
  /** Dotted name, e.g. "graph.connect". The MCP tool name replaces dots with underscores. */
  name: N;
  title: string;
  /** One or two sentences an LLM can act on. */
  description: string;
  input: I;
  needs: Needs;
  /** Exposed as an MCP tool (default true). UI-only plumbing (canvas moves, file dialogs) sets false. */
  mcp?: boolean;
  /** Reads only: runs immediately instead of waiting in the queue, never logged. */
  readOnly?: boolean;
  /** Safety: runs immediately, ahead of whatever the queue is busy with (STOP must never wait for a long command). */
  urgent?: boolean;
  /** Irreversible or affects stored data (MCP `destructiveHint`). */
  destructive?: boolean;
  /** Logging: "always" (default for mutating commands), "mcp" (only calls from an AI), "never". */
  log?: 'always' | 'mcp' | 'never';
  run(ctx: CommandContext, input: z.output<I>): Promise<O>;
  /** One-line activity text, e.g. "speed.value → leds.level". */
  summarize?(input: z.output<I>, result: O): string;
}

/** Declares a command. The literal name is kept in the type so the UI gets typed calls (see api/index.ts). */
export function defineCommand<const N extends string, I extends z.ZodType, O>(def: CommandDef<I, O, N>): CommandDef<I, O, N> {
  return def;
}

/** A tool as announced to MCP clients. */
export interface ToolManifestEntry {
  name: string;
  title: string;
  description: string;
  inputSchema: Record<string, unknown>;
  annotations: { readOnlyHint: boolean; destructiveHint: boolean; idempotentHint: boolean; openWorldHint: boolean };
}

const ACTIVITY_LIMIT = 300;
/** Repeated edits of the same thing within this window collapse into one activity line. */
const COALESCE_MS = 1500;

export class Registry {
  private readonly commands = new Map<string, CommandDef>();
  private tail: Promise<unknown> = Promise.resolve();
  private seq = 0;

  constructor(private readonly platform: Platform) {}

  register(defs: Record<string, CommandDef<z.ZodType, unknown>> | readonly CommandDef<z.ZodType, unknown>[]): void {
    for (const def of Object.values(defs)) {
      if (this.commands.has(def.name)) throw new Error(`duplicate command ${def.name}`);
      this.commands.set(def.name, def);
    }
  }

  has(name: string): boolean {
    return this.commands.has(name);
  }

  /** Validates the input, checks preconditions, runs the command (queued unless read-only) and logs it. */
  async execute(name: string, rawInput: unknown, source: ActivitySource = 'you'): Promise<unknown> {
    const def = this.commands.get(name);
    if (!def) throw new AppError('unknown_cmd', `Unknown command "${name}"`);
    const parsed = def.input.safeParse(rawInput ?? {});
    if (!parsed.success) {
      const issue = parsed.error.issues[0];
      throw new AppError('bad_args', `${name}: ${issue?.path.join('.') || 'input'} ${issue?.message ?? 'is invalid'}`);
    }
    const run = () => this.runOne(def, parsed.data, source);
    if (def.readOnly || def.urgent) return run();
    const result = this.tail.then(run, run);
    this.tail = result.catch(() => undefined);
    return result;
  }

  /** Tool list for the MCP server (desktop shell). */
  manifest(): ToolManifestEntry[] {
    return [...this.commands.values()]
      .filter((def) => def.mcp !== false)
      .map((def) => ({
        name: def.name.replace(/\./g, '_'),
        title: def.title,
        description: def.description,
        inputSchema: z.toJSONSchema(def.input, { target: 'draft-2020-12', io: 'input', unrepresentable: 'any' }) as Record<string, unknown>,
        annotations: {
          readOnlyHint: Boolean(def.readOnly),
          destructiveHint: Boolean(def.destructive),
          idempotentHint: Boolean(def.readOnly),
          openWorldHint: false,
        },
      }));
  }

  /** Resolves an MCP tool name ("graph_connect") to a command name ("graph.connect"); UI-only commands have none. */
  commandForTool(tool: string): string | null {
    for (const def of this.commands.values()) {
      if (def.mcp !== false && def.name.replace(/\./g, '_') === tool) return def.name;
    }
    return null;
  }

  // -------------------------------------------------------------------------------------------------------------------

  private async runOne(def: CommandDef, input: unknown, source: ActivitySource): Promise<unknown> {
    try {
      checkNeeds(def.needs);
      const before = getState().graph.doc;
      const result = await def.run({ source, platform: this.platform }, input);
      if (source === 'ai') noteAiEdit(before, getState().graph.doc);
      this.log(def, input, result, source, null);
      return result;
    } catch (error) {
      const appError = toAppError(error);
      this.log(def, input, undefined, source, appError);
      throw appError;
    }
  }

  private log(def: CommandDef, input: unknown, result: unknown, source: ActivitySource, error: AppError | null): void {
    const mode = def.log ?? (def.readOnly ? 'mcp' : 'always');
    if (mode === 'never' || (mode === 'mcp' && source !== 'ai')) return;
    let summary = '';
    try {
      summary = error ? error.message : (def.summarize?.(input as never, result as never) ?? '');
    } catch {
      summary = '';
    }
    const entry: ActivityEntry = {
      seq: ++this.seq,
      at: Date.now(),
      source,
      command: def.name,
      summary,
      ok: !error,
      ...(error ? { error: error.toJSON() } : {}),
    };
    useStore.setState((state) => ({ activity: appendActivity(state.activity, entry) }));
    if (source === 'ai') useStore.setState((state) => ({ mcp: { ...state.mcp, lastCallAt: entry.at } }));
  }
}

function appendActivity(list: ActivityEntry[], entry: ActivityEntry): ActivityEntry[] {
  const last = list[list.length - 1];
  const coalesce =
    last && last.ok && entry.ok && last.source === entry.source && last.command === entry.command &&
    entry.at - last.at < COALESCE_MS && sameSubject(last.summary, entry.summary);
  const next = coalesce ? [...list.slice(0, -1), entry] : [...list, entry];
  return next.length > ACTIVITY_LIMIT ? next.slice(-ACTIVITY_LIMIT) : next;
}

/** "motor.max_speed = 80" and "motor.max_speed = 81" are the same subject. */
function sameSubject(a: string, b: string): boolean {
  return a.split(' = ')[0] === b.split(' = ')[0];
}

function checkNeeds(needs: Needs): void {
  if (needs === 'none') return;
  const session = getSession();
  if (!session || getState().connection.status !== 'ready') {
    throw new AppError('disconnected', 'No device is connected. Connect one first (or use the simulator).');
  }
  if (needs === 'control' && !getState().device.hello?.control) {
    throw new AppError('busy', 'Another app controls this device.');
  }
}
