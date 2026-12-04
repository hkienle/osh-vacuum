/**
 * The Settings tab: the parameters the configuration pinned (PLAN §7.7). Values live in the working graph, so a change
 * previews live like any edit and Apply stores it.
 */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { commitEdit } from '../edit';
import { Empty, ParamValueInput, follow } from './common';
import { getState } from '../../state/store';
import { AppError } from '../../protocol/errors';
import { deriveSettings } from '../../model/settings';
import { setParams, findNode } from '../../model/graph';
import { hasErrors, paramIssue } from '../../model/validate';
import type { ConfigDoc, ParamValue } from '../../protocol/messages';

export const settingsCommands = {
  get: defineCommand({
    name: 'settings.get',
    title: 'Read the Settings tab',
    description: 'The pinned parameters of the working configuration with current values, ranges and units, grouped by module.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async () => {
      const { doc } = getState().graph;
      const groups = deriveSettings(doc, getState().catalog.index);
      return {
        groups: groups.map((g) => ({
          module: g.node,
          title: g.title,
          fields: g.fields.map((f) => ({
            key: `${f.node}.${f.param.id}`,
            label: f.label,
            type: f.param.type,
            value: f.value,
            ...(f.param.min !== undefined ? { min: f.param.min } : {}),
            ...(f.param.max !== undefined ? { max: f.param.max } : {}),
            ...(f.param.unit ? { unit: f.param.unit } : {}),
            ...(f.param.options ? { options: f.param.options } : {}),
          })),
        })),
      };
    },
  }),

  set: defineCommand({
    name: 'settings.set',
    title: 'Change settings',
    description: 'Changes Settings tab values, keyed "module.parameter". Takes effect live; configs_save stores them.',
    input: z.object({ values: z.record(z.string(), ParamValueInput).describe('e.g. {"speed.levels": [40, 70, 100]}') }),
    needs: 'none',
    run: async (ctx, input) => {
      const entries = Object.entries(input.values);
      if (!entries.length) return { ok: true, problems: [] };
      let doc: ConfigDoc = getState().graph.doc;
      for (const [key, value] of entries) doc = applySetting(doc, key, value);
      follow(ctx, 'settings');
      const [first] = entries;
      const [node, param] = splitKey(first![0]);
      const problems = commitEdit(doc, entries.length === 1 ? { kind: 'param', node, param, value: first![1] } : { kind: 'structure' });
      return { ok: !hasErrors(problems), problems };
    },
    summarize: (input) => Object.entries(input.values).map(([k, v]) => `${k} = ${JSON.stringify(v)}`).join(', '),
    describe: (input, _result, names) =>
      Object.entries(input.values)
        .map(([k, v]) => `${names.ref(k)} = ${names.value(k, v)}`)
        .join(', '),
  }),
};

function splitKey(key: string): [string, string] {
  const dot = key.indexOf('.');
  if (dot < 1) throw new AppError('bad_args', `"${key}" must look like "module.parameter"`);
  return [key.slice(0, dot), key.slice(dot + 1)];
}

function applySetting(doc: ConfigDoc, key: string, value: ParamValue): ConfigDoc {
  const [nodeId, paramId] = splitKey(key);
  const node = findNode(doc, nodeId);
  if (!node) throw new AppError('not_found', `No module "${nodeId}"`);
  const param = getState().catalog.index.param(node.type, paramId);
  if (!param) throw new AppError('not_found', `"${nodeId}" has no parameter "${paramId}"`);
  const issue = paramIssue(param, value);
  if (issue) throw new AppError('bad_args', `${key}: ${issue}`);
  return setParams(doc, getState().catalog.index, nodeId, { [paramId]: value });
}
