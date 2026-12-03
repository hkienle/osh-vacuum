/** Shared input schemas and helpers of the App API commands. */
import { z } from 'zod';
import type { CommandContext } from '../registry';
import { parsePortRef, type PortRef } from '../../model/ports';
import { AppError } from '../../protocol/errors';
import { getState, patch, type Tab } from '../../state/store';

/** "node.port". */
export const PortRefText = z
  .string()
  .regex(/^[a-z][a-z0-9_]*\.[a-z0-9_]+$/, 'must look like "node.port"')
  .describe('Port reference "<node id>.<port id>", e.g. "speed.value"');

export const NodeIdText = z
  .string()
  .regex(/^[a-z][a-z0-9_]{0,15}$/, 'a–z, 0–9 and _, starting with a letter, at most 16 characters')
  .describe('Module id, e.g. "motor"');

export const ConfigIdText = z
  .string()
  .regex(/^[a-z0-9-]{1,32}$/, 'a–z, 0–9 and -, at most 32 characters')
  .describe('Configuration id, e.g. "laser-input"');

export const ParamValueInput = z
  .union([z.number(), z.boolean(), z.string(), z.array(z.number())])
  .describe('Parameter value: number, true/false, text, "#RRGGBB" colour or a list of numbers');

export const Empty = z.object({});

export function ref(text: string): PortRef {
  const parsed = parsePortRef(text);
  if (!parsed) throw new AppError('bad_args', `"${text}" is not a port reference`);
  return parsed;
}

/** With "Follow AI" on, calls from an AI bring the affected tab to the front so the user sees the change. */
export function follow(ctx: CommandContext, tab: Tab, focusNode?: string): void {
  if (ctx.source !== 'ai' || !getState().ui.followAi) return;
  patch('ui', { tab, ...(focusNode ? { focusNode } : {}) });
}
