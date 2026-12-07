import { beforeEach, describe, expect, it } from 'vitest';
import { z } from 'zod';
import { Registry, defineCommand, type CommandDef } from './registry';
import { AppError } from '../protocol/errors';
import { askUser, useConfirm } from '../state/confirm';
import { getState, initialState, useStore } from '../state/store';
import type { Platform } from '../platform';

/** Two commands like the app's: one asks the person first (like `confirmDiscard`), one just changes something. */
let ran: string[] = [];
const commands = {
  ask: defineCommand({
    name: 'test.ask',
    title: 'Switch configuration',
    description: 'Asks, then switches.',
    input: z.object({ tag: z.string() }),
    needs: 'none',
    run: async (ctx, input) => {
      const ok = await askUser({ title: 'Discard changes?', body: '', confirm: 'Discard', requestedBy: ctx.source });
      if (!ok) throw new AppError('cancelled', 'Cancelled: the working graph has unsaved changes');
      ran.push(input.tag);
      return {};
    },
  }),
  edit: defineCommand({
    name: 'test.edit',
    title: 'Add a module',
    description: 'Changes the graph.',
    input: z.object({ tag: z.string() }),
    needs: 'none',
    run: async (_ctx, input) => {
      ran.push(input.tag);
      return {};
    },
  }),
  fail: defineCommand({
    name: 'test.fail',
    title: 'Break',
    description: 'Fails.',
    input: z.object({}),
    needs: 'none',
    run: async () => {
      throw new AppError('busy', 'Another app controls this device.');
    },
  }),
};

let registry: Registry;

beforeEach(() => {
  useStore.setState(initialState());
  useConfirm.setState({ pending: null });
  ran = [];
  registry = new Registry({} as Platform);
  registry.register(commands as unknown as Record<string, CommandDef>);
});

const question = () => useConfirm.getState().pending;
/** Lets queued commands reach their turn. */
const settle = () => new Promise((resolve) => setTimeout(resolve, 0));
const outcome = (promise: Promise<unknown>) => promise.then(() => 'ran', (error: AppError) => error.code);

describe('AI calls the MCP server gave up on', () => {
  it('never runs a call that timed out while it waited behind a question, and runs its retry once', async () => {
    const yours = registry.execute('test.ask', { tag: 'switch' }, 'you');
    await settle();
    expect(question()?.requestedBy).toBe('you');
    const timedOut = outcome(registry.execute('test.edit', { tag: 'first try' }, 'ai', 1));
    registry.cancel(1);
    const retry = outcome(registry.execute('test.edit', { tag: 'retry' }, 'ai', 2));
    await settle();
    expect(question()?.requestedBy).toBe('you');

    question()!.resolve(true);
    await yours;
    expect(await timedOut).toBe('cancelled');
    expect(await retry).toBe('ran');
    expect(ran).toEqual(['switch', 'retry']);
  });

  it('withdraws only the question of the call that timed out', async () => {
    const asking = outcome(registry.execute('test.ask', { tag: 'switch' }, 'ai', 1));
    const queued = outcome(registry.execute('test.edit', { tag: 'edit' }, 'ai', 2));
    await settle();
    registry.cancel(2);
    await settle();
    expect(question()?.title).toBe('Discard changes?');

    registry.cancel(1);
    expect(question()).toBeNull();
    expect(await asking).toBe('cancelled');
    expect(await queued).toBe('cancelled');
    expect(ran).toEqual([]);
  });

  it('leaves the questions of the person alone', async () => {
    const yours = outcome(registry.execute('test.ask', { tag: 'switch' }, 'you'));
    await settle();
    registry.cancel(1);
    expect(question()).not.toBeNull();
    question()!.resolve(false);
    expect(await yours).toBe('cancelled');
  });
});

describe('activity of a cancelled command', () => {
  it('records a "no" as cancelled, neither ok nor failed', async () => {
    const asking = outcome(registry.execute('test.ask', { tag: 'switch' }, 'you'));
    await settle();
    question()!.resolve(false);
    await asking;
    await outcome(registry.execute('test.fail', {}, 'you'));
    const [cancelled, failed] = getState().activity;
    expect(cancelled).toMatchObject({ command: 'test.ask', ok: false, cancelled: true, error: { code: 'cancelled' } });
    expect(failed).toMatchObject({ command: 'test.fail', ok: false, error: { code: 'busy' } });
    expect(failed!.cancelled).toBeUndefined();
  });
});
