/**
 * Copy and paste of modules (PLAN §9.6). A copy goes to an in-app clipboard and, best effort, to the system clipboard
 * as JSON, so a fragment can also be pasted into a chat or from one. WebKit (the macOS desktop shell) fires no `paste`
 * event without a text field, so `⌘V` falls back to the in-app copy when no fragment arrives through the event.
 */
import { z } from 'zod';
import { ConfigLink, ConfigNode } from '../../protocol/messages';
import { extractFragment, type Fragment } from '../../model/graph';

const MARKER = 'caznic_fragment';

const ClipboardFragment = z.object({ [MARKER]: z.literal(1), nodes: z.array(ConfigNode).min(1), links: z.array(ConfigLink) });

let copied: Fragment | null = null;

/** Copies modules with their inner links. */
export function copyFragment(doc: Parameters<typeof extractFragment>[0], ids: readonly string[]): void {
  copied = extractFragment(doc, ids);
  const text = JSON.stringify({ [MARKER]: 1, ...copied }, null, 2);
  navigator.clipboard?.writeText(text).catch(() => undefined);
}

/** The in-app copy, if any. */
export function copiedFragment(): Fragment | null {
  return copied;
}

/** A fragment from pasted text, or null when the text is something else. */
export function parseFragment(text: string | undefined | null): Fragment | null {
  if (!text || !text.includes(MARKER)) return null;
  try {
    const parsed = ClipboardFragment.safeParse(JSON.parse(text));
    return parsed.success ? { nodes: parsed.data.nodes, links: parsed.data.links } : null;
  } catch {
    return null;
  }
}
