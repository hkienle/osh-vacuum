/** Graph commands: everything that edits the working graph (PLAN §8.4 "graph_*"). */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { applyDoc, commitEdit, endEditMerge, history } from '../edit';
import { ConfigIdText, Empty, NodeIdText, ParamValueInput, PortRefText, follow, ref } from './common';
import { getState, patch } from '../../state/store';
import { AppError } from '../../protocol/errors';
import { ConfigDoc, ConfigLink, ConfigNode, GraphLoadResult } from '../../protocol/messages';
import * as graph from '../../model/graph';
import { tidyLayout } from '../../model/layout';
import { migrateConfig } from '../../model/migrate';
import { hasErrors, mergeProblems, validateConfig } from '../../model/validate';
import { typesCompatible } from '../../model/ports';
import { linksHiddenBy } from '../../model/wiring';
import { getSession } from '../../device/session';
import { preview } from '../../device/preview';
import { confirmJ40Uart } from './j40';

const doc = () => getState().graph.doc;
const catalog = () => getState().catalog.index;

const EditResult = (problems: ReturnType<typeof validateConfig>) => ({
  ok: !hasErrors(problems),
  problems,
});

/** Halfway between two modules and a little below, for a module put into the link between them. */
function between(a: string, b: string): { x: number; y: number } {
  const p = graph.findNode(doc(), a)?.ui;
  const q = graph.findNode(doc(), b)?.ui;
  return p && q ? { x: Math.round((p.x + q.x) / 2), y: Math.round((p.y + q.y) / 2) + 96 } : placement(a);
}

/** A free spot right of the rightmost node, or next to `near`. */
function placement(near?: string): { x: number; y: number } {
  const nodes = doc().nodes;
  const anchor = near ? graph.findNode(doc(), near) : undefined;
  if (anchor?.ui) return { x: anchor.ui.x + 288, y: anchor.ui.y };
  const maxX = Math.max(0, ...nodes.map((n) => n.ui?.x ?? 0));
  return nodes.length ? { x: maxX + 288, y: 40 } : { x: 80, y: 80 };
}

export const graphCommands = {
  get: defineCommand({
    name: 'graph.get',
    title: 'Read the working graph',
    description: 'Returns the working graph (the configuration being edited and previewed on the device), its problems and the state of every module.',
    input: z.object({ include_ui: z.boolean().optional().describe('Include canvas positions') }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      const state = getState();
      const document = input.include_ui ? state.graph.doc : stripUi(state.graph.doc);
      return {
        config: document,
        problems: mergeProblems(state.graph.problems, state.graph.deviceProblems),
        preview: state.graph.preview,
        unsaved: isUnsaved(),
        nodes: state.device.nodeStatus,
      };
    },
  }),

  set: defineCommand({
    name: 'graph.set',
    title: 'Replace the working graph',
    description: 'Replaces the whole working graph with a configuration document (format of CONFIG-FORMAT.md). Runs as a preview; use configs_save to store it.',
    input: z.object({ json: z.union([z.string(), z.record(z.string(), z.unknown())]).describe('Configuration as JSON text or object') }),
    needs: 'none',
    run: async (ctx, input) => {
      const next = migrateConfig(typeof input.json === 'string' ? JSON.parse(input.json) : input.json);
      const laidOut = next.nodes.every((n) => n.ui) ? next : graph.moveNodes(next, tidyLayout(next, catalog()));
      follow(ctx, 'configuration');
      return EditResult(commitEdit(laidOut, { kind: 'structure' }));
    },
    summarize: (_input, result) => (result.ok ? 'replaced the graph' : `replaced the graph, ${result.problems.length} problems`),
    describe: (_input, result) => (result.ok ? '' : `${result.problems.length} problems`),
  }),

  addNode: defineCommand({
    name: 'graph.add_node',
    title: 'Add a module',
    description: 'Adds a module of a catalog type (see catalog_list) to the working graph. Returns its id.',
    input: z.object({
      type: z.string().describe('Node type, e.g. "map_range" or "drv:sht40"'),
      id: NodeIdText.optional(),
      params: z.record(z.string(), ParamValueInput).optional(),
      label: z.string().max(40).optional(),
      near: NodeIdText.optional().describe('Place next to this module'),
      x: z.number().optional(),
      y: z.number().optional(),
      link_from: PortRefText.optional().describe('Output port that feeds the new module (first compatible input)'),
      link_to: PortRefText.optional().describe('Input port the new module feeds (first compatible output)'),
    }),
    needs: 'none',
    run: async (ctx, input) => {
      const at = input.x !== undefined && input.y !== undefined ? { x: input.x, y: input.y } : placement(input.near);
      const added = graph.addNode(doc(), catalog(), { ...input, ...at });
      const id = added.id;
      const links = { linkFrom: input.link_from ? ref(input.link_from) : undefined, linkTo: input.link_to ? ref(input.link_to) : undefined };
      const next = graph.wireNewNode(added.doc, catalog(), id, links);
      await confirmJ40Uart(ctx, next.nodes.filter((n) => n.id === id));
      follow(ctx, 'configuration', id);
      const problems = commitEdit(next, { kind: 'structure' });
      patch('graph', { selection: [id] });
      return { id, ...EditResult(problems) };
    },
    summarize: (input, result) => `${result.id} (${input.type})`,
    describe: (_input, result, names) => names.module(result.id),
  }),

  removeNodes: defineCommand({
    name: 'graph.remove_nodes',
    title: 'Remove modules',
    description: 'Removes modules and all their links and pinned settings.',
    input: z.object({ nodes: z.array(NodeIdText).min(1) }),
    needs: 'none',
    run: async (ctx, input) => {
      follow(ctx, 'configuration');
      const problems = commitEdit(graph.removeNodes(doc(), input.nodes), { kind: 'structure' });
      patch('graph', { selection: getState().graph.selection.filter((id) => !input.nodes.includes(id)) });
      return EditResult(problems);
    },
    summarize: (input) => input.nodes.join(', '),
    describe: (input, _result, names) => names.modules(input.nodes),
  }),

  remove: defineCommand({
    name: 'graph.remove',
    title: 'Delete the selection',
    description: 'Removes modules (with their links) and single links in one step, as the Delete key does.',
    input: z.object({
      nodes: z.array(NodeIdText).default([]),
      links: z.array(z.object({ from: PortRefText, to: PortRefText })).default([]),
    }),
    needs: 'none',
    mcp: false,
    run: async (_ctx, input) => {
      let next = input.nodes.length ? graph.removeNodes(doc(), input.nodes) : doc();
      for (const link of input.links) next = graph.disconnect(next, ref(link.to), ref(link.from));
      const problems = commitEdit(next, { kind: 'structure' });
      patch('graph', { selection: getState().graph.selection.filter((id) => !input.nodes.includes(id)) });
      return EditResult(problems);
    },
    summarize: (input) => [...input.nodes, ...input.links.map((l) => `${l.from} ✕ ${l.to}`)].join(', '),
    describe: (input, _result, names) =>
      [input.nodes.length ? names.modules(input.nodes) : '', input.links.length ? `${input.links.length} ${input.links.length === 1 ? 'link' : 'links'}` : '']
        .filter(Boolean)
        .join(', '),
  }),

  setParams: defineCommand({
    name: 'graph.set_params',
    title: 'Set module parameters',
    description:
      'Sets parameters of one module (see catalog_get for names, types and ranges). Single values take effect live. ' +
      'unlink_hidden also removes the links of ports the new values hide (show_if), in the same step.',
    input: z.object({
      node: NodeIdText,
      params: z.record(z.string(), ParamValueInput),
      unlink_hidden: z.boolean().optional().describe('Remove the links of ports the new values hide'),
    }),
    needs: 'none',
    run: async (ctx, input) => {
      follow(ctx, 'configuration', input.node);
      const hidden = input.unlink_hidden ? linksHiddenBy(doc(), catalog(), input.node, input.params) : [];
      let next = graph.setParams(doc(), catalog(), input.node, input.params);
      for (const [from, to] of hidden) next = graph.disconnect(next, ref(to), ref(from));
      const entries = Object.entries(input.params);
      const node = graph.findNode(next, input.node)!;
      const structural =
        hidden.length > 0 || entries.length !== 1 || entries.some(([key]) => catalog().param(node.type, key)?.rebuild);
      const edit = structural
        ? ({ kind: 'structure' } as const)
        : ({ kind: 'param', node: input.node, param: entries[0]![0], value: entries[0]![1] } as const);
      return EditResult(commitEdit(next, edit));
    },
    summarize: (input) => Object.entries(input.params).map(([k, v]) => `${input.node}.${k} = ${JSON.stringify(v)}`).join(', '),
    describe: (input, _result, names) =>
      Object.entries(input.params)
        .map(([k, v]) => `${names.ref(`${input.node}.${k}`)} = ${names.value(`${input.node}.${k}`, v)}`)
        .join(', '),
  }),

  connect: defineCommand({
    name: 'graph.connect',
    title: 'Connect two ports',
    description:
      'Links an output port to an input port. An existing link into that input is replaced. A link that closes a feedback ' +
      'loop needs a unit delay in it: pass insert_previous to put a Previous value module into the link.',
    input: z.object({
      from: PortRefText.describe('Output port'),
      to: PortRefText.describe('Input port'),
      insert_previous: z.boolean().optional().describe('Link through a new Previous value module (for a feedback loop)'),
    }),
    needs: 'none',
    run: async (ctx, input) => {
      const from = ref(input.from);
      const to = ref(input.to);
      assertCompatible(from.node, from.port, to.node, to.port);
      follow(ctx, 'configuration');
      if (!input.insert_previous) return { ...EditResult(commitEdit(graph.connect(doc(), from, to), { kind: 'structure' })), id: null };
      const { doc: next, id } = graph.connectThroughPrevious(doc(), catalog(), { from, to, ...between(from.node, to.node) });
      return { ...EditResult(commitEdit(next, { kind: 'structure' })), id };
    },
    summarize: (input) => `${input.from} → ${input.insert_previous ? 'previous value → ' : ''}${input.to}`,
    describe: (input, result, names) =>
      `${names.ref(input.from)} → ${result.id ? `${names.module(result.id)} → ` : ''}${names.ref(input.to)}`,
  }),

  disconnect: defineCommand({
    name: 'graph.disconnect',
    title: 'Disconnect a port',
    description: 'Removes the link into an input port (optionally only when it comes from the given output).',
    input: z.object({ to: PortRefText.describe('Input port'), from: PortRefText.optional() }),
    needs: 'none',
    run: async (ctx, input) => {
      follow(ctx, 'configuration');
      const next = graph.disconnect(doc(), ref(input.to), input.from ? ref(input.from) : undefined);
      return EditResult(commitEdit(next, { kind: 'structure' }));
    },
    summarize: (input) => `${input.from ?? '…'} ✕ ${input.to}`,
    describe: (input, _result, names) => names.ref(input.to),
  }),

  reconnect: defineCommand({
    name: 'graph.reconnect',
    title: 'Move a link',
    description: 'Moves one end of a link (dragging a wire end) in one step.',
    input: z.object({
      old_from: PortRefText,
      old_to: PortRefText,
      from: PortRefText,
      to: PortRefText,
      insert_previous: z.boolean().optional(),
    }),
    needs: 'none',
    mcp: false,
    run: async (_ctx, input) => {
      const from = ref(input.from);
      const to = ref(input.to);
      assertCompatible(from.node, from.port, to.node, to.port);
      const without = graph.disconnect(doc(), ref(input.old_to), ref(input.old_from));
      const next = input.insert_previous
        ? graph.connectThroughPrevious(without, catalog(), { from, to, ...between(from.node, to.node) }).doc
        : graph.connect(without, from, to);
      return EditResult(commitEdit(next, { kind: 'structure' }));
    },
    summarize: (input) => `${input.from} → ${input.to}`,
    describe: (input, _result, names) => `${names.ref(input.from)} → ${names.ref(input.to)}`,
  }),

  insertNode: defineCommand({
    name: 'graph.insert_node',
    title: 'Put a module into a link',
    description:
      'Puts an existing module into a link: from → its first free fitting input, its first fitting output → to (a module ' +
      'dragged onto a wire). Optionally moves it to x, y.',
    input: z.object({
      node: NodeIdText,
      from: PortRefText.describe('Output port of the existing link'),
      to: PortRefText.describe('Input port of the existing link'),
      x: z.number().optional(),
      y: z.number().optional(),
    }),
    needs: 'none',
    run: async (ctx, input) => {
      const at = input.x !== undefined && input.y !== undefined ? { x: input.x, y: input.y } : undefined;
      const next = graph.insertNodeInto(doc(), catalog(), { node: input.node, from: ref(input.from), to: ref(input.to), at });
      follow(ctx, 'configuration', input.node);
      return EditResult(commitEdit(next, { kind: 'structure' }));
    },
    summarize: (input) => `${input.node} into ${input.from} → ${input.to}`,
    describe: (input, _result, names) => `${names.module(input.node)} into ${names.ref(input.from)} → ${names.ref(input.to)}`,
  }),

  insertBetween: defineCommand({
    name: 'graph.insert_between',
    title: 'Insert a module into a link',
    description:
      'Puts a new module into an existing link: from → module → to (e.g. a map_range between a sensor and the motor speed). ' +
      'The first compatible input and output of the module are used.',
    input: z.object({
      type: z.string().describe('Node type, e.g. "map_range"'),
      from: PortRefText.describe('Output port of the existing link'),
      to: PortRefText.describe('Input port of the existing link'),
      params: z.record(z.string(), ParamValueInput).optional(),
    }),
    needs: 'none',
    run: async (ctx, input) => {
      const from = ref(input.from);
      const to = ref(input.to);
      const { doc: next, id } = graph.insertBetween(doc(), catalog(), { ...input, from, to, ...between(from.node, to.node) });
      follow(ctx, 'configuration', id);
      const problems = commitEdit(next, { kind: 'structure' });
      patch('graph', { selection: [id] });
      return { id, ...EditResult(problems) };
    },
    summarize: (input, result) => `${result.id} (${input.type}) into ${input.from} → ${input.to}`,
    describe: (input, result, names) => `${names.module(result.id)} into ${names.ref(input.from)} → ${names.ref(input.to)}`,
  }),

  duplicateNodes: defineCommand({
    name: 'graph.duplicate_nodes',
    title: 'Duplicate modules',
    description: 'Copies modules with their parameters and the links between them. The copies get new ids and are selected.',
    input: z.object({ nodes: z.array(NodeIdText).min(1) }),
    needs: 'none',
    run: async (ctx, input) => {
      follow(ctx, 'configuration');
      return pasteFragment(graph.extractFragment(doc(), input.nodes), DUPLICATE_OFFSET);
    },
    summarize: (_input, result) => result.ids.join(', '),
    describe: (_input, result, names) => names.modules(result.ids),
  }),

  paste: defineCommand({
    name: 'graph.paste',
    title: 'Paste modules',
    description: 'Inserts modules copied from a configuration (clipboard fragment).',
    input: z.object({
      fragment: z.object({ nodes: z.array(ConfigNode), links: z.array(ConfigLink) }),
      at: z.object({ x: z.number(), y: z.number() }).optional().describe('Canvas position of the top-left module'),
    }),
    needs: 'none',
    mcp: false,
    run: async (_ctx, input) => {
      const left = Math.min(...input.fragment.nodes.map((n) => n.ui?.x ?? 0));
      const top = Math.min(...input.fragment.nodes.map((n) => n.ui?.y ?? 0));
      const offset = input.at ? { x: input.at.x - left, y: input.at.y - top } : DUPLICATE_OFFSET;
      return pasteFragment(input.fragment, offset);
    },
    summarize: (_input, result) => result.ids.join(', '),
    describe: (_input, result, names) => names.modules(result.ids),
  }),

  renameNode: defineCommand({
    name: 'graph.rename_node',
    title: 'Rename a module',
    description: 'Changes the id and/or the label of a module. Links and settings follow.',
    input: z.object({ node: NodeIdText, id: NodeIdText.optional(), label: z.string().max(40).optional() }),
    needs: 'none',
    run: async (_ctx, input) => {
      const next = graph.renameNode(doc(), input.node, input);
      const idChanged = input.id !== undefined && input.id !== input.node;
      if (idChanged) patch('graph', { selection: getState().graph.selection.map((s) => (s === input.node ? input.id! : s)) });
      return EditResult(commitEdit(next, { kind: idChanged ? 'structure' : 'layout' }));
    },
    summarize: (input) => [input.node, input.id && `→ ${input.id}`, input.label && `"${input.label}"`].filter(Boolean).join(' '),
    describe: (input, _result, names) => (input.label ? `"${input.label}"` : names.module(input.id ?? input.node)),
  }),

  moveNodes: defineCommand({
    name: 'graph.move_nodes',
    title: 'Move modules on the canvas',
    description: 'Sets canvas positions of modules.',
    input: z.object({ positions: z.record(z.string(), z.object({ x: z.number(), y: z.number() })) }),
    needs: 'none',
    mcp: false,
    log: 'never',
    run: async (_ctx, input) => {
      commitEdit(graph.moveNodes(doc(), input.positions), { kind: 'layout' });
      return {};
    },
  }),

  layout: defineCommand({
    name: 'graph.layout',
    title: 'Tidy the canvas',
    description: 'Arranges modules automatically, left to right by signal flow.',
    input: z.object({ nodes: z.array(NodeIdText).optional() }),
    needs: 'none',
    run: async (ctx, input) => {
      follow(ctx, 'configuration');
      commitEdit(graph.moveNodes(doc(), tidyLayout(doc(), catalog(), input.nodes)), { kind: 'layout' });
      return {};
    },
  }),

  pinSettings: defineCommand({
    name: 'graph.pin_settings',
    title: 'Choose the Settings tab',
    description: 'Sets which module parameters appear on the Settings tab, in order, with optional labels.',
    input: z.object({
      settings: z.array(z.object({ node: NodeIdText, param: z.string(), label: z.string().max(40).optional() })),
    }),
    needs: 'none',
    run: async (ctx, input) => {
      follow(ctx, 'settings');
      // Pins are app metadata stored by Apply; the running graph does not change.
      return EditResult(commitEdit(graph.setSettingPins(doc(), input.settings), { kind: 'layout' }));
    },
    summarize: (input) => `${input.settings.length} settings`,
    describe: (input) => `${input.settings.length} settings`,
  }),

  togglePin: defineCommand({
    name: 'graph.toggle_pin',
    title: 'Pin a parameter to Settings',
    description: 'Adds or removes one parameter on the Settings tab.',
    input: z.object({ node: NodeIdText, param: z.string() }),
    needs: 'none',
    mcp: false,
    run: async (_ctx, input) => {
      commitEdit(graph.togglePin(doc(), input.node, input.param), { kind: 'layout' });
      return { pinned: graph.isPinned(doc(), input.node, input.param) };
    },
    summarize: (input, result) => `${input.node}.${input.param} ${result.pinned ? 'pinned' : 'unpinned'}`,
    describe: (input, result, names) => `${names.ref(`${input.node}.${input.param}`)} ${result.pinned ? 'shown in Settings' : 'removed from Settings'}`,
  }),

  validate: defineCommand({
    name: 'graph.validate',
    title: 'Validate the working graph',
    description: 'Checks the working graph in the app and, when connected, on the device. Returns all problems, and whether the device runs an older graph than this one (then graph_send sends it).',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async () => {
      const local = validateConfig(doc(), catalog(), getState().device.hello?.limits);
      const session = getSession();
      const device_behind = Boolean(session) && getState().graph.behind;
      if (!session || hasErrors(local)) return { ok: !hasErrors(local), problems: local, device_behind };
      const device = await session.sendDocument('graph.load', JSON.stringify(doc()), { dry: true }, GraphLoadResult);
      const problems = [...local.filter((p) => p.severity === 'warning'), ...device.problems];
      return { ok: !hasErrors(problems), problems, device_behind };
    },
  }),

  send: defineCommand({
    name: 'graph.send',
    title: 'Send the graph to the device',
    description: 'Sends the whole working graph to the device as a preview. Needed when the device runs an older graph (graph_validate reports device_behind), for example after a reconnect.',
    input: Empty,
    needs: 'control',
    run: async () => {
      if (hasErrors(getState().graph.problems)) throw new AppError('invalid_graph', 'Fix the problems first', { details: getState().graph.problems });
      await preview.resend();
      const { behind, deviceProblems } = getState().graph;
      return { sent: !behind, problems: deviceProblems };
    },
  }),

  undo: defineCommand({
    name: 'graph.undo',
    title: 'Undo',
    description: 'Undoes the last graph edit (also edits made by an AI).',
    input: Empty,
    needs: 'none',
    run: async () => {
      const previous = history.undo(doc());
      if (!previous) throw new AppError('not_found', 'Nothing to undo');
      endEditMerge();
      return EditResult(applyDoc(previous, { kind: 'structure' }));
    },
  }),

  redo: defineCommand({
    name: 'graph.redo',
    title: 'Redo',
    description: 'Redoes the last undone graph edit.',
    input: Empty,
    needs: 'none',
    run: async () => {
      const next = history.redo(doc());
      if (!next) throw new AppError('not_found', 'Nothing to redo');
      endEditMerge();
      return EditResult(applyDoc(next, { kind: 'structure' }));
    },
  }),

  rename: defineCommand({
    name: 'graph.rename_config',
    title: 'Rename the working configuration',
    description: 'Sets the name (and optionally the id) of the configuration being edited. Stored with configs_save.',
    input: z.object({ name: z.string().min(1).max(40), id: ConfigIdText.optional(), note: z.string().max(200).optional() }),
    needs: 'none',
    run: async (_ctx, input) => {
      const next = ConfigDoc.parse({ ...doc(), name: input.name, ...(input.id ? { id: input.id } : {}), ...(input.note !== undefined ? { note: input.note } : {}) });
      commitEdit(next, { kind: 'layout' });
      return {};
    },
    summarize: (input) => `"${input.name}"`,
    describe: (input) => `"${input.name}"`,
  }),

  setMenu: defineCommand({
    name: 'graph.set_menu',
    title: 'Set up the device menu',
    description:
      'Turns the device menu (PLUS + MINUS held 2 s: the Settings on the display) on or off and chooses the display it opens on. Without display the first display of the configuration shows it.',
    input: z.object({ on: z.boolean(), display: z.string().nullable().optional() }),
    needs: 'none',
    run: async (_ctx, input) => {
      const current = doc();
      if (input.on && input.display) {
        const node = graph.findNode(current, input.display);
        if (!node) throw new AppError('not_found', `No module "${input.display}"`);
        if (!catalog().get(node.type)?.driver?.display) throw new AppError('bad_args', `"${input.display}" is no display`);
      }
      const { menu: _menu, ...rest } = current;
      const menu = !input.on ? false : input.display ? { display: input.display } : undefined;
      commitEdit(ConfigDoc.parse(menu === undefined ? rest : { ...rest, menu }), { kind: 'structure' });
      return {};
    },
    summarize: (input) => (input.on ? `on${input.display ? `, on ${input.display}` : ''}` : 'off'),
    describe: (input) => (input.on ? `Device menu on${input.display ? ` (${input.display})` : ''}` : 'Device menu off'),
  }),
};

const DUPLICATE_OFFSET = { x: 32, y: 32 };

function pasteFragment(fragment: graph.Fragment, offset: { x: number; y: number }) {
  if (fragment.nodes.length === 0) throw new AppError('bad_args', 'Nothing to paste');
  const { doc: next, ids } = graph.insertFragment(doc(), catalog(), fragment, offset);
  const problems = commitEdit(next, { kind: 'structure' });
  patch('graph', { selection: ids });
  return { ids, ...EditResult(problems) };
}

function assertCompatible(fromNode: string, fromPort: string, toNode: string, toPort: string): void {
  const a = graph.findNode(doc(), fromNode);
  const b = graph.findNode(doc(), toNode);
  if (!a) throw new AppError('not_found', `No module "${fromNode}"`);
  if (!b) throw new AppError('not_found', `No module "${toNode}"`);
  const out = catalog().output(a.type, fromPort);
  const inp = catalog().input(b.type, toPort);
  if (!out) throw new AppError('not_found', `"${fromNode}" has no output "${fromPort}"`);
  if (!inp) throw new AppError('not_found', `"${toNode}" has no input "${toPort}"`);
  if (!typesCompatible(out.type, inp.type)) throw new AppError('bad_args', `${out.type} output cannot feed a ${inp.type} input`);
}

/** The document without canvas positions (labels stay: they are what people call the modules). */
function stripUi(document: ConfigDoc): Omit<ConfigDoc, 'nodes'> & { nodes: unknown[] } {
  return {
    ...document,
    nodes: document.nodes.map(({ ui, ...rest }) => (ui?.label ? { ...rest, label: ui.label } : rest)),
  };
}

/** The working graph differs from the stored active configuration (behaviour or layout). */
export function isUnsaved(): boolean {
  const { graph: g, configs } = getState();
  return graph.hasUnsavedEdits(g.doc, configs.stored);
}
