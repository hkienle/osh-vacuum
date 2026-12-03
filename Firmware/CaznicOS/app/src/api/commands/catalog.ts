/** The node type catalog the device reports: what modules exist and how they are described. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { getState } from '../../state/store';
import { AppError } from '../../protocol/errors';
import { NodeCategory } from '../../protocol/messages';

const catalog = () => getState().catalog.index;

export const catalogCommands = {
  list: defineCommand({
    name: 'catalog.list',
    title: 'List module types',
    description: 'Node types the device offers, with category and a one-line summary. Use catalog_get for ports and parameters.',
    input: z.object({
      category: NodeCategory.optional(),
      query: z.string().optional().describe('Matches type, name and summary'),
    }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      const needle = input.query?.toLowerCase();
      const types = catalog()
        .descriptors.filter((d) => !input.category || d.category === input.category)
        .filter((d) => !needle || `${d.type} ${d.name} ${d.summary}`.toLowerCase().includes(needle))
        .map((d) => ({ type: d.type, name: d.name, category: d.category, summary: d.summary, ...(d.expert ? { expert: true } : {}) }));
      if (!catalog().size) throw new AppError('disconnected', 'The catalog comes from the device. Connect a device or the simulator first.');
      return { types };
    },
  }),

  get: defineCommand({
    name: 'catalog.get',
    title: 'Describe module types',
    description: 'Full descriptors: inputs and outputs with types and units, parameters with ranges, defaults and explanations.',
    input: z.object({ types: z.array(z.string()).min(1).max(20) }),
    needs: 'none',
    readOnly: true,
    run: async (_ctx, input) => {
      const missing = input.types.filter((t) => !catalog().has(t));
      if (missing.length) throw new AppError('not_found', `Unknown type(s): ${missing.join(', ')}. See catalog_list.`);
      return { types: input.types.map((t) => catalog().get(t)) };
    },
  }),
};
