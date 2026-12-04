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
import { dismissAiQuestion, setQuestionOwner } from '../state/confirm';
import { getSession } from '../device/session';
import { noteAiEdit } from './edit';
import { namesFor, type Names } from './names';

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
  /** One-line activity text with ids for Expert mode, e.g. "speed.value → leds.level". */
  summarize?(input: z.output<I>, result: O): string;
  /** The same in plain words for Simple mode, e.g. "Speed levels › Value → LED strip › Level". Without it Simple
   *  mode shows the title alone, so leave it out rather than repeat ids. */
  describe?(input: z.output<I>, result: O, names: Names): string;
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
  /** MCP calls by their id: waiting in the queue, running, or dropped because the server gave up on them. */
  private readonly calls = new Map<number, 'queued' | 'running' | 'dropped'>();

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

  /**
   * Validates the input, checks preconditions, runs the command (queued unless read-only) and logs it. `callId` is
   * the MCP server's id of an AI call, so that `cancel` can find it.
   */
  async execute(name: string, rawInput: unknown, source: ActivitySource = 'you', callId?: number): Promise<unknown> {
    const def = this.commands.get(name);
    if (!def) throw new AppError('unknown_cmd', `Unknown command "${name}"`);
    const parsed = def.input.safeParse(rawInput ?? {});
    if (!parsed.success) {
      const issue = parsed.error.issues[0];
      throw new AppError('bad_args', `${name}: ${issue?.path.join('.') || 'input'} ${issue?.message ?? 'is invalid'}`);
    }
    if (def.readOnly || def.urgent) return this.runOne(def, parsed.data, source);
    if (callId !== undefined) this.calls.set(callId, 'queued');
    const run = () => this.runQueued(def, parsed.data, source, callId);
    const result = this.tail.then(run, run);
    this.tail = result.catch(() => undefined);
    return result;
  }

  /**
   * The MCP server gave up on a call (it timed out, and the AI may already have tried again). If it still waits in
   * the queue, behind a question the person has not answered yet, it never runs; if it runs, its own open question is
   * withdrawn (answered no). Questions of other calls stay.
   */
  cancel(callId: number): void {
    const state = this.calls.get(callId);
    if (state === 'queued') this.calls.set(callId, 'dropped');
    else if (state === 'running') dismissAiQuestion(callId);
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

  /** A queued command's turn. Queued commands run one at a time, so a question asked now belongs to this call. */
  private async runQueued(def: CommandDef, input: unknown, source: ActivitySource, callId: number | undefined): Promise<unknown> {
    if (callId === undefined) return this.runOne(def, input, source);
    const dropped = this.calls.get(callId) === 'dropped';
    this.calls.set(callId, 'running');
    setQuestionOwner(callId);
    try {
      return await this.runOne(def, input, source, dropped);
    } finally {
      setQuestionOwner(undefined);
      this.calls.delete(callId);
    }
  }

  private async runOne(def: CommandDef, input: unknown, source: ActivitySource, dropped = false): Promise<unknown> {
    try {
      if (dropped) throw new AppError('cancelled', 'Cancelled: the AI stopped waiting while it was queued');
      checkNeeds(def.needs);
      const before = getState();
      const result = await def.run({ source, platform: this.platform }, input);
      if (source === 'ai') noteAiEdit(before.graph.doc, getState().graph.doc);
      this.log(def, input, result, source, null, before);
      return result;
    } catch (error) {
      const appError = toAppError(error);
      this.log(def, input, undefined, source, appError, getState());
      throw appError;
    }
  }

  private log(
    def: CommandDef,
    input: unknown,
    result: unknown,
    source: ActivitySource,
    error: AppError | null,
    before: ReturnType<typeof getState>,
  ): void {
    const mode = def.log ?? (def.readOnly ? 'mcp' : 'always');
    if (mode === 'never' || (mode === 'mcp' && source !== 'ai')) return;
    const summary = error ? error.message : attempt(() => def.summarize?.(input as never, result as never));
    const plain = error ? error.message : attempt(() => def.describe?.(input as never, result as never, namesAround(before)));
    const entry: ActivityEntry = {
      seq: ++this.seq,
      at: Date.now(),
      source,
      command: def.name,
      title: def.title,
      summary,
      plain,
      ok: !error,
      ...(error?.code === 'cancelled' ? { cancelled: true } : {}),
      ...(error ? { error: error.toJSON() } : {}),
    };
    useStore.setState((state) => ({ activity: appendActivity(state.activity, entry) }));
    if (source === 'ai') useStore.setState((state) => ({ mcp: { ...state.mcp, lastCallAt: entry.at } }));
  }
}

/** A summary text, or '' when the command has none or it throws (a log line never breaks a command). */
function attempt(text: () => string | undefined): string {
  try {
    return text() ?? '';
  } catch {
    return '';
  }
}

/** Names from the state after the command, falling back to the state before it (for removed things). */
function namesAround(before: ReturnType<typeof getState>): Names {
  const after = getState();
  return namesFor({
    docs: [after.graph.doc, before.graph.doc],
    configs: [...after.configs.items, ...before.configs.items],
    catalog: after.catalog.index,
  });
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
