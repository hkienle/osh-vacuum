/**
 * Configuration format migrations (PLAN §4.7).
 *
 * Format 1 is the only format so far. When format 2 arrives, add one pure function per step (1 → 2) with fixtures in
 * migrate.test.ts; `migrateConfig` applies them in order and reports what changed so the user can confirm.
 */
import { ConfigDoc } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import { CONFIG_FORMAT } from './graph';

/** `detail`: say what exactly is wrong (the parser's or the schema's words), for Expert mode and AI clients. */
export interface ParseOptions {
  detail?: boolean;
}

const NOT_A_CONFIG = 'This file is not a CaznicOS configuration';

/** Parses JSON text into a configuration of the current format, or throws an AppError explaining why not. */
export function parseConfigText(text: string, opts: ParseOptions = {}): ConfigDoc {
  let raw: unknown;
  try {
    raw = JSON.parse(text);
  } catch (error) {
    throw new AppError('bad_args', opts.detail === false ? `${NOT_A_CONFIG}.` : `${NOT_A_CONFIG}: ${(error as Error).message}`);
  }
  return migrateConfig(raw, opts);
}

export function migrateConfig(raw: unknown, opts: ParseOptions = {}): ConfigDoc {
  const parsed = ConfigDoc.safeParse(raw);
  if (!parsed.success) {
    const issue = parsed.error.issues[0];
    if (opts.detail === false) throw new AppError('bad_args', `${NOT_A_CONFIG}.`);
    throw new AppError('bad_args', `${NOT_A_CONFIG}: ${issue?.path.join('.') || 'document'} ${issue?.message ?? ''}`.trim());
  }
  if (parsed.data.caznic > CONFIG_FORMAT) {
    throw new AppError('unsupported', `Configuration format ${parsed.data.caznic} is newer than this app. Update the app.`);
  }
  return { ...parsed.data, settings: parsed.data.settings ?? [] };
}
