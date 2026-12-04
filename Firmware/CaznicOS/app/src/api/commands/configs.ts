/**
 * Stored configurations on the device (PLAN §6.3 "cfg.*"): list, switch, Apply (save), Revert, manage, import, export.
 *
 * Apply stores the working graph exactly as the app holds it (canvas positions included) with `cfg.write` and makes it
 * the active configuration, so what was previewed is what is stored.
 */
import { z } from 'zod';
import { defineCommand, type CommandContext } from '../registry';
import { confirmJ40Uart } from './j40';
import { applyDoc, commitEdit, history } from '../edit';
import { ConfigIdText, Empty, follow } from './common';
import { isUnsaved } from './graph';
import { requireSession } from '../../device/session';
import { preview } from '../../device/preview';
import { releaseDraft, restoreDraft } from '../../device/drafts';
import { AppError } from '../../protocol/errors';
import { ConfigDoc, GraphLoadResult } from '../../protocol/messages';
import { getState, patch } from '../../state/store';
import { askUser } from '../../state/confirm';
import { toast } from '../../state/toast';
import { emptyConfig, moveNodes, slugConfigId } from '../../model/graph';
import { migrateConfig, parseConfigText } from '../../model/migrate';
import { hasErrors, validateConfig } from '../../model/validate';
import { tidyLayout } from '../../model/layout';

const CfgOk = z.looseObject({});

/**
 * Stores `doc` on the device under its id; with `activate` it also becomes the running configuration. Returns the set
 * values the device dropped because they no longer fit the stored configuration ("<node>.<param>").
 */
async function writeConfig(doc: ConfigDoc, activate: boolean): Promise<string[]> {
  const problems = validateConfig(doc, getState().catalog.index, getState().device.hello?.limits);
  if (hasErrors(problems)) throw new AppError('invalid_graph', 'The configuration has problems', { details: problems });
  const session = requireSession();
  const write = async () => {
    const result = await session.sendDocument('cfg.write', JSON.stringify(doc), { activate }, GraphLoadResult);
    if (hasErrors(result.problems)) throw new AppError('invalid_graph', 'The device reports problems', { details: result.problems });
    if (activate && result.g !== undefined) patch('graph', { generation: result.g });
    return result.dropped;
  };
  const dropped = await (activate ? session.ownChange(write) : write());
  await session.refreshConfigs();
  await session.refreshValues();
  return dropped;
}

/** The document sets a hardware parameter, which the device may move into the hardware profile when storing it. */
function carriesHardware(doc: ConfigDoc): boolean {
  const catalog = getState().catalog.index;
  return doc.nodes.some((n) => Object.keys(n.params ?? {}).some((key) => catalog.param(n.type, key)?.hardware));
}

/** Tells the person which of their settings Apply dropped (proposal §5.2). */
function noteDropped(doc: ConfigDoc, dropped: string[]): void {
  if (!dropped.length) return;
  const names = dropped.map((key) => settingName(doc, key));
  toast({
    kind: 'info',
    title: dropped.length === 1 ? 'A changed setting was reset' : `${dropped.length} changed settings were reset`,
    detail: `${names.join(', ')}: no longer in this configuration, or outside its range now.`,
  });
}

function settingName(doc: ConfigDoc, key: string): string {
  const [nodeId, paramId] = [key.slice(0, key.indexOf('.')), key.slice(key.indexOf('.') + 1)];
  const node = doc.nodes.find((n) => n.id === nodeId);
  const catalog = getState().catalog.index;
  const param = node ? catalog.param(node.type, paramId) : undefined;
  return node && param ? `${catalog.title(node)} › ${param.name}` : key;
}

/**
 * Asks before a command drops unsaved edits of the working graph; throws `cancelled` when the person says no. A yes
 * also ends their draft once the editor leaves the configuration.
 */
async function confirmDiscard(ctx: CommandContext, action: { doing: string; verb: string }): Promise<void> {
  if (!isUnsaved()) return;
  const { doc } = getState().graph;
  const ok = await askUser({
    title: 'Discard unsaved changes?',
    body: `The changes to "${doc.name}" are not stored. ${action.doing} drops them.`,
    confirm: `Discard and ${action.verb}`,
    danger: true,
    requestedBy: ctx.source,
  });
  if (!ok) throw new AppError('cancelled', 'Cancelled: the working graph has unsaved changes');
  releaseDraft(doc.id);
}

/** Parser and schema details for Expert mode and AI clients; Simple mode just says it is no configuration. */
function parseDetail(ctx: CommandContext): { detail: boolean } {
  return { detail: ctx.source === 'ai' || getState().ui.mode === 'expert' };
}

/** Asks before Apply overwrites a different stored configuration. */
async function confirmOverwrite(ctx: CommandContext, id: string): Promise<void> {
  const target = getState().configs.items.find((c) => c.id === id);
  if (!target || id === getState().configs.active) return;
  const ok = await askUser({
    title: `Replace "${target.name}"?`,
    body: `A configuration with the id "${id}" is already stored. Saving replaces it; this cannot be undone.`,
    confirm: 'Replace',
    danger: true,
    requestedBy: ctx.source,
  });
  if (!ok) throw new AppError('cancelled', 'Cancelled');
}

/** An id not used by a stored configuration, derived from `base`. */
function freeConfigId(base: string): string {
  const taken = new Set(getState().configs.items.map((c) => c.id));
  const stem = slugConfigId(base);
  if (!taken.has(stem)) return stem;
  for (let n = 2; ; n++) {
    const candidate = `${stem.slice(0, 29)}-${n}`;
    if (!taken.has(candidate)) return candidate;
  }
}

/** Switches the device to a stored configuration and loads it as the new working graph. */
async function activateStored(id: string): Promise<void> {
  const session = requireSession();
  await preview.reset();
  await session.ownChange(async () => {
    await session.client.request('cfg.activate', { id }, { schema: CfgOk });
    await session.refreshGraph();
  });
  history.reset();
  await session.refreshConfigs();
  await session.refreshStatus();
  patch('graph', { canUndo: false, canRedo: false });
}

export const configCommands = {
  list: defineCommand({
    name: 'configs.list',
    title: 'List stored configurations',
    description: 'Configurations stored on the device, which one is active, and whether the working graph has unsaved changes.',
    input: Empty,
    needs: 'device',
    readOnly: true,
    run: async () => {
      await requireSession().refreshConfigs();
      const { configs, graph } = getState();
      return { active: configs.active, items: configs.items, working: { id: graph.doc.id, name: graph.doc.name, unsaved: isUnsaved() } };
    },
  }),

  get: defineCommand({
    name: 'configs.get',
    title: 'Read a stored configuration',
    description: 'Returns a stored configuration as a JSON document.',
    input: z.object({ id: ConfigIdText }),
    needs: 'device',
    readOnly: true,
    run: async (_ctx, input) => requireSession().readConfig(input.id),
  }),

  activate: defineCommand({
    name: 'configs.activate',
    title: 'Switch configuration',
    description:
      'Makes a stored configuration active and runs it. When the working graph has unsaved changes the user is asked first. Unsaved edits kept from an earlier session come back into the editor (restored_edits).',
    input: z.object({ id: ConfigIdText }),
    needs: 'control',
    run: async (ctx, input) => {
      await confirmDiscard(ctx, { doing: 'Switching', verb: 'switch' });
      await activateStored(input.id);
      const restored = await restoreDraft(ctx.platform.prefs);
      follow(ctx, restored ? 'configuration' : 'dashboard');
      return { active: input.id, restored_edits: restored };
    },
    summarize: (input) => input.id,
    describe: (input, _result, names) => names.config(input.id),
  }),

  save: defineCommand({
    name: 'configs.save',
    title: 'Apply (save the working graph)',
    description: 'Stores the working graph on the device and makes it the active configuration. Give a new id (and name) to save as a new configuration; replacing another stored configuration asks the user.',
    input: z.object({ id: ConfigIdText.optional(), name: z.string().min(1).max(40).optional() }),
    needs: 'control',
    run: async (ctx, input) => {
      await confirmOverwrite(ctx, input.id ?? getState().graph.doc.id);
      await preview.flush();
      const working = getState().graph.doc;
      const doc = ConfigDoc.parse({ ...working, ...(input.id ? { id: input.id } : {}), ...(input.name ? { name: input.name } : {}) });
      await confirmJ40Uart(ctx, doc.nodes);
      const dropped = await writeConfig(doc, true);
      // Stored under another id: the old configuration's draft is done with.
      if (doc.id !== working.id) releaseDraft(working.id);
      // The device moves hardware values into My vacuum (proposal §5.4): the editor takes the document as stored.
      const stored = carriesHardware(doc) ? await requireSession().readConfig(doc.id) : doc;
      patch('configs', { stored, active: doc.id });
      if (input.id || input.name || stored !== doc) applyDoc(stored, { kind: 'layout' });
      patch('graph', { preview: false, behind: false });
      noteDropped(doc, dropped);
      return { id: doc.id, name: doc.name, ...(dropped.length ? { dropped_settings: dropped } : {}) };
    },
    summarize: (_input, result) => `${result.name} (${result.id})`,
    describe: (_input, result) => `"${result.name}"`,
  }),

  revert: defineCommand({
    name: 'configs.revert',
    title: 'Revert to the stored configuration',
    description: 'Drops the unsaved preview; the device runs the stored active configuration again. Undo brings the changes back.',
    input: Empty,
    needs: 'control',
    run: async () => {
      const before = getState().graph.doc;
      const session = requireSession();
      releaseDraft(before.id);
      await preview.reset();
      await session.ownChange(async () => {
        await session.client.request('cfg.revert', {}, { schema: CfgOk });
        await session.refreshGraph();
      });
      history.record(before);
      patch('graph', { canUndo: history.canUndo, canRedo: history.canRedo });
      return {};
    },
  }),

  create: defineCommand({
    name: 'configs.new',
    title: 'New configuration',
    description:
      'Starts a new working configuration (empty, or a copy of the current one) under a new id. Apply stores it. Starting an empty one while the working graph has unsaved changes asks the user first.',
    input: z.object({ name: z.string().min(1).max(40), copy: z.boolean().optional().describe('Start from the current working graph') }),
    needs: 'none',
    run: async (ctx, input) => {
      // A copy takes the unsaved changes along; an empty start drops them.
      if (!input.copy) await confirmDiscard(ctx, { doing: 'Starting a new configuration', verb: 'start' });
      const id = freeConfigId(input.name);
      const base = input.copy ? { ...getState().graph.doc, id, name: input.name } : emptyConfig(id, input.name);
      follow(ctx, 'configuration');
      commitEdit(ConfigDoc.parse(base), { kind: 'structure' });
      return { id };
    },
    summarize: (input, result) => `"${input.name}" (${result.id})`,
    describe: (input) => `"${input.name}"`,
  }),

  rename: defineCommand({
    name: 'configs.rename',
    title: 'Rename a stored configuration',
    description: 'Changes the name (and optionally the id) of a stored configuration.',
    input: z.object({ id: ConfigIdText, name: z.string().min(1).max(40), new_id: ConfigIdText.optional() }),
    needs: 'control',
    run: async (_ctx, input) => {
      const session = requireSession();
      await session.client.request('cfg.rename', input, { schema: CfgOk });
      await session.refreshConfigs();
      const { graph, configs } = getState();
      if (graph.doc.id === input.id) {
        const renamed = (doc: ConfigDoc) => ({ ...doc, id: input.new_id ?? doc.id, name: input.name });
        applyDoc(renamed(graph.doc), { kind: 'layout' });
        if (configs.stored) patch('configs', { stored: renamed(configs.stored) });
      }
      return {};
    },
    summarize: (input) => `${input.id} → "${input.name}"`,
    describe: (input) => `"${input.name}"`,
  }),

  remove: defineCommand({
    name: 'configs.delete',
    title: 'Delete a stored configuration',
    description: 'Deletes a stored configuration. The active one and "default" cannot be deleted. The user confirms in the app.',
    input: z.object({ id: ConfigIdText }),
    needs: 'control',
    destructive: true,
    run: async (ctx, input) => {
      const item = getState().configs.items.find((c) => c.id === input.id);
      if (!item) throw new AppError('not_found', `No configuration "${input.id}"`);
      const ok = await askUser({
        title: `Delete "${item.name}"?`,
        body: 'The configuration is removed from the device. This cannot be undone; export it first to keep a copy.',
        confirm: 'Delete',
        danger: true,
        requestedBy: ctx.source,
      });
      if (!ok) throw new AppError('cancelled', 'Cancelled');
      await requireSession().client.request('cfg.delete', { id: input.id }, { schema: CfgOk });
      await requireSession().refreshConfigs();
      return {};
    },
    summarize: (input) => input.id,
    describe: (input, _result, names) => names.config(input.id),
  }),

  duplicate: defineCommand({
    name: 'configs.duplicate',
    title: 'Duplicate a stored configuration',
    description: 'Stores a copy of a configuration under a new id.',
    input: z.object({ id: ConfigIdText, name: z.string().min(1).max(40).optional(), new_id: ConfigIdText.optional() }),
    needs: 'control',
    run: async (_ctx, input) => {
      const source = await requireSession().readConfig(input.id);
      const name = input.name ?? `${source.name} copy`;
      const copy = { ...source, id: input.new_id ?? freeConfigId(name), name };
      await writeConfig(copy, false);
      return { id: copy.id };
    },
    summarize: (input, result) => `${input.id} → ${result.id}`,
    describe: (input, _result, names) => names.config(input.id),
  }),

  import: defineCommand({
    name: 'configs.import',
    title: 'Import a configuration',
    description: 'Stores a configuration given as JSON on the device (under a free id unless replace is set); optionally activates it, asking the user first when that drops unsaved changes.',
    input: z.object({
      json: z.union([z.string(), z.record(z.string(), z.unknown())]),
      activate: z.boolean().optional(),
      replace: z.boolean().optional().describe('Overwrite a stored configuration with the same id'),
    }),
    needs: 'control',
    run: async (ctx, input) => {
      let doc = typeof input.json === 'string' ? parseConfigText(input.json, parseDetail(ctx)) : migrateConfig(input.json, parseDetail(ctx));
      if (!input.replace && getState().configs.items.some((c) => c.id === doc.id)) doc = { ...doc, id: freeConfigId(doc.id) };
      if (!doc.nodes.every((n) => n.ui)) doc = moveNodes(doc, tidyLayout(doc, getState().catalog.index));
      if (input.activate) await confirmDiscard(ctx, { doing: 'Activating the import', verb: 'activate' });
      await writeConfig(doc, false);
      if (input.activate) await activateStored(doc.id);
      return { id: doc.id, name: doc.name };
    },
    summarize: (_input, result) => `"${result.name}" (${result.id})`,
    describe: (_input, result) => `"${result.name}"`,
  }),

  exportFile: defineCommand({
    name: 'configs.export_file',
    title: 'Export to a file',
    description: 'Saves a configuration (default: the working graph) as a JSON file.',
    input: z.object({ id: ConfigIdText.optional() }),
    needs: 'none',
    mcp: false,
    run: async (ctx, input) => {
      const doc = input.id ? await requireSession().readConfig(input.id) : getState().graph.doc;
      await ctx.platform.files.save(`${doc.id}.caznic.json`, JSON.stringify(doc, null, 2) + '\n');
      return { file: `${doc.id}.caznic.json` };
    },
    summarize: (_input, result) => result.file,
    describe: (_input, result) => result.file,
  }),

  importFile: defineCommand({
    name: 'configs.import_file',
    title: 'Import from a file',
    description: 'Opens a configuration file and loads it as the working graph (Apply stores it). Unsaved changes ask first.',
    input: Empty,
    needs: 'none',
    mcp: false,
    run: async (ctx) => {
      const text = await ctx.platform.files.open('.json,application/json');
      if (text === null) return { opened: false };
      const doc = parseConfigText(text, parseDetail(ctx));
      await confirmDiscard(ctx, { doing: 'Opening the file', verb: 'open' });
      const laidOut = doc.nodes.every((n) => n.ui) ? doc : moveNodes(doc, tidyLayout(doc, getState().catalog.index));
      const id = getState().configs.items.some((c) => c.id === laidOut.id) ? freeConfigId(laidOut.id) : laidOut.id;
      commitEdit({ ...laidOut, id }, { kind: 'structure' });
      patch('ui', { tab: 'configuration' });
      return { opened: true, id };
    },
    summarize: (_input, result) => (result.opened ? `${result.id}` : 'cancelled'),
    describe: (_input, result) => (result.opened ? '' : 'cancelled'),
  }),
};
