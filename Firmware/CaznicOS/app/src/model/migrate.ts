/**
 * Configuration format migrations (PLAN §4.7).
 *
 * Format 1 is the only format so far. When format 2 arrives, add one pure function per step (1 → 2) with fixtures in
 * migrate.test.ts; `migrateConfig` applies them in order and reports what changed so the user can confirm.
 */
import { ConfigDoc } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import { CONFIG_FORMAT } from './graph';

/** Parses JSON text into a configuration of the current format, or throws an AppError explaining why not. */
export function parseConfigText(text: string): ConfigDoc {
  let raw: unknown;
  try {
    raw = JSON.parse(text);
  } catch (error) {
    throw new AppError('bad_args', `Not valid JSON: ${(error as Error).message}`);
  }
  return migrateConfig(raw);
}

export function migrateConfig(raw: unknown): ConfigDoc {
  const parsed = ConfigDoc.safeParse(raw);
  if (!parsed.success) {
    const issue = parsed.error.issues[0];
    throw new AppError('bad_args', `Not a CaznicOS configuration: ${issue?.path.join('.') || 'document'} ${issue?.message ?? ''}`.trim());
  }
  if (parsed.data.caznic > CONFIG_FORMAT) {
    throw new AppError('unsupported', `Configuration format ${parsed.data.caznic} is newer than this app. Update the app.`);
  }
  return { ...parsed.data, settings: parsed.data.settings ?? [] };
}
