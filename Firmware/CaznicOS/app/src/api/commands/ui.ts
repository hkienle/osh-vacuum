/** What the person sees: tabs, panels, selection, Simple/Expert, theme and design. Plus `app.status` for MCP clients. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty, NodeIdText } from './common';
import { getState, patch } from '../../state/store';
import { findNode } from '../../model/graph';
import { AppError } from '../../protocol/errors';

const TabInput = z.enum(['dashboard', 'configuration', 'settings']);
const PanelInput = z.enum(['configurations', 'drivers', 'bus', 'firmware', 'log', 'simulator']);

export const uiCommands = {
  status: defineCommand({
    name: 'app.status',
    title: 'App status',
    description: 'App version and shell, connection state, visible tab and Simple/Expert mode. Start here.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async (ctx) => {
      const { connection, ui, device, graph, configs } = getState();
      return {
        app: { version: ctx.platform.version, shell: ctx.platform.kind },
        connection: { status: connection.status, transport: connection.kind, device: device.hello?.name ?? null },
        tab: ui.tab,
        mode: ui.mode,
        working_graph: { id: graph.doc.id, name: graph.doc.name, nodes: graph.doc.nodes.length, preview: graph.preview },
        active_configuration: configs.active,
      };
    },
  }),

  navigate: defineCommand({
    name: 'ui.navigate',
    title: 'Show a tab or panel',
    description: 'Brings a tab (and optionally a device panel) to the front so the user sees what you are working on.',
    input: z.object({ tab: TabInput.optional(), panel: PanelInput.nullable().optional().describe('Device panel; null closes it') }),
    needs: 'none',
    log: 'mcp',
    run: async (_ctx, input) => {
      patch('ui', { ...(input.tab ? { tab: input.tab } : {}), ...(input.panel !== undefined ? { devicePanel: input.panel } : {}) });
      return {};
    },
    summarize: (input) => [input.tab, input.panel].filter(Boolean).join(' · '),
    describe: (input) => [input.tab, input.panel].filter(Boolean).join(' · '),
  }),

  select: defineCommand({
    name: 'ui.select',
    title: 'Select modules',
    description: 'Selects modules in the editor and centres the view on them.',
    input: z.object({
      nodes: z.array(NodeIdText),
      reveal: z.boolean().optional().describe('Also switch to the Configuration tab and centre the first module'),
    }),
    needs: 'none',
    // Selection is view state: it skips the command queue so clicks never wait behind a device round trip.
    readOnly: true,
    log: 'mcp',
    run: async (ctx, input) => {
      const doc = getState().graph.doc;
      const missing = input.nodes.filter((id) => !findNode(doc, id));
      if (missing.length) throw new AppError('not_found', `No module(s): ${missing.join(', ')}`);
      patch('graph', { selection: input.nodes });
      const reveal = input.reveal ?? (ctx.source === 'ai' && getState().ui.followAi);
      if (reveal) patch('ui', { tab: 'configuration', focusNode: input.nodes[0] ?? null });
      return {};
    },
    summarize: (input) => input.nodes.join(', '),
    describe: (input, _result, names) => names.modules(input.nodes),
  }),

  setMode: defineCommand({
    name: 'ui.set_mode',
    title: 'Simple or Expert',
    description: 'Simple hides expert parameters and module types; Expert shows everything.',
    input: z.object({ mode: z.enum(['simple', 'expert']) }),
    needs: 'none',
    mcp: false,
    log: 'never',
    run: async (ctx, input) => {
      patch('ui', { mode: input.mode });
      await ctx.platform.prefs.set('ui.mode', input.mode);
      return {};
    },
  }),

  setTheme: defineCommand({
    name: 'ui.set_theme',
    title: 'Theme',
    description: 'Light, dark or follow the system.',
    input: z.object({ theme: z.enum(['light', 'dark', 'system']) }),
    needs: 'none',
    mcp: false,
    log: 'never',
    run: async (ctx, input) => {
      patch('ui', { theme: input.theme });
      await ctx.platform.prefs.set('ui.theme', input.theme);
      return {};
    },
  }),

  setDesign: defineCommand({
    name: 'ui.set_design',
    title: 'Design',
    description: 'Classic (hard lines, orange) or Modern (soft lines, purple).',
    input: z.object({ design: z.enum(['classic', 'modern']) }),
    needs: 'none',
    mcp: false,
    log: 'never',
    run: async (ctx, input) => {
      patch('ui', { design: input.design });
      await ctx.platform.prefs.set('ui.design', input.design);
      return {};
    },
  }),

  setFollowAi: defineCommand({
    name: 'ui.set_follow_ai',
    title: 'Follow AI',
    description: 'When on, the app switches to the tab an AI is working in.',
    input: z.object({ follow: z.boolean() }),
    needs: 'none',
    mcp: false,
    log: 'never',
    run: async (ctx, input) => {
      patch('ui', { followAi: input.follow });
      await ctx.platform.prefs.set('ui.followAi', input.follow);
      return {};
    },
  }),
};
