/**
 * Unsaved edits that outlive the page (PLAN §7.4): a reload, closing the app or a dropped link must not cost the
 * person their work. The working graph is kept in the preferences as a draft per device and configuration while it
 * differs from the stored version, and comes back into the editor when that configuration is loaded again.
 *
 * A restored draft is not sent to the device on its own: like after a reconnect, the editor shows it as "not on the
 * device yet" and Send puts it there. A draft ends when the person stores it (Apply), drops it (Revert, undo back to the
 * stored version) or leaves the configuration with "Discard".
 */
import type { Platform } from '../platform';
import { ConfigDoc, type HelloResult } from '../protocol/messages';
import { getState, patch, useStore, type AppState } from '../state/store';
import { hasUnsavedEdits } from '../model/graph';
import { validateConfig } from '../model/validate';

type Prefs = Platform['prefs'];

interface Draft {
  doc: ConfigDoc;
  /** Fingerprint of the stored version the edits started from (null: nothing was stored). */
  base: string | null;
  at: number;
}

const SAVE_DELAY_MS = 300;

/** Which device a draft belongs to: its MAC, which survives renaming the device (its name where there is none). */
export function deviceOf(hello: HelloResult | null): string | null {
  return hello?.mac ?? hello?.name ?? null;
}

/** The preference key of one configuration's draft on one device. */
export function draftKey(device: string, configId: string): string {
  return `draft:${device}:${configId}`;
}

/**
 * Loads the draft of the configuration the editor just got from the device, if there is one with edits. The draft is
 * marked as not on the device and a notice says it is back. Returns true when it was restored.
 */
export async function restoreDraft(prefs: Prefs): Promise<boolean> {
  const { device, graph, configs, catalog } = getState();
  const owner = deviceOf(device.hello);
  if (!owner) return false;
  const draft = parseDraft(await prefs.get<unknown>(draftKey(owner, graph.doc.id)).catch(() => undefined));
  if (!draft || draft.doc.id !== graph.doc.id || !hasUnsavedEdits(draft.doc, configs.stored)) return false;
  if (JSON.stringify(draft.doc) === JSON.stringify(graph.doc)) return false; // the device still runs it
  patch('graph', { doc: draft.doc, problems: validateConfig(draft.doc, catalog.index), behind: true, deviceProblems: [], selection: [] });
  const moved = draft.base !== fingerprint(configs.stored);
  const back = `Unsaved changes to "${draft.doc.name}" are back from last time.`;
  const next = moved
    ? `${back} They started from an older stored version: Apply stores yours, Revert keeps the stored one.`
    : `${back} Send in the problems bar puts them on the device, Revert drops them.`;
  patch('device', { notice: device.notice ? `${device.notice} ${next}` : next });
  return true;
}

/**
 * Keeps the drafts up to date while a device is connected and ready. Writes are batched and also go out when the page
 * is hidden or unloaded. Returns a function that stops watching (and writes what is pending).
 */
export function watchDrafts(prefs: Prefs): () => void {
  const pending = new Map<string, Draft | null>();
  let timer: ReturnType<typeof setTimeout> | undefined;
  /** What the last evaluation saw, to tell "dropped" and "left" apart from "just loaded". */
  let last: { device: string; id: string; unsaved: boolean } | null = null;

  const flush = () => {
    clearTimeout(timer);
    for (const [key, value] of pending) void prefs.set(key, value).catch(() => undefined);
    pending.clear();
  };
  const queue = (key: string, value: Draft | null) => {
    pending.set(key, value);
    clearTimeout(timer);
    timer = setTimeout(flush, SAVE_DELAY_MS);
  };

  const evaluate = (state: AppState) => {
    const device = deviceOf(state.device.hello);
    if (state.connection.status !== 'ready' || !device) {
      last = null;
      return;
    }
    const { doc } = state.graph;
    const unsaved = hasUnsavedEdits(doc, state.configs.stored);
    if (unsaved) queue(draftKey(device, doc.id), { doc, base: fingerprint(state.configs.stored), at: Date.now() });
    // Back to the stored version (Apply, Revert, undo): the draft is done.
    else if (last?.device === device && last.id === doc.id && last.unsaved) queue(draftKey(device, doc.id), null);
    // Another configuration (switched with Discard, saved under a new id): the old one's edits are gone or stored.
    if (last?.device === device && last.id !== doc.id) queue(draftKey(device, last.id), null);
    last = { device, id: doc.id, unsaved };
  };

  const unsubscribe = useStore.subscribe((state, prev) => {
    const moved = state.graph.doc !== prev.graph.doc || state.configs.stored !== prev.configs.stored;
    if (moved || state.connection.status !== prev.connection.status || state.device.hello !== prev.device.hello) evaluate(state);
  });
  const onHidden = () => {
    if (document.visibilityState === 'hidden') flush();
  };
  window.addEventListener('pagehide', flush);
  document.addEventListener('visibilitychange', onHidden);
  return () => {
    unsubscribe();
    window.removeEventListener('pagehide', flush);
    document.removeEventListener('visibilitychange', onHidden);
    flush();
  };
}

function parseDraft(value: unknown): Draft | null {
  if (!value || typeof value !== 'object') return null;
  const { doc, base, at } = value as Partial<Record<keyof Draft, unknown>>;
  const parsed = ConfigDoc.safeParse(doc);
  if (!parsed.success) return null;
  return { doc: parsed.data, base: typeof base === 'string' ? base : null, at: typeof at === 'number' ? at : 0 };
}

/** Fingerprints by document: the stored version stays the same object while the person edits (a drag is many edits). */
const fingerprints = new WeakMap<ConfigDoc, string>();

/** A short, stable fingerprint of a stored document (FNV-1a over its JSON). */
function fingerprint(doc: ConfigDoc | null): string | null {
  if (!doc) return null;
  const known = fingerprints.get(doc);
  if (known) return known;
  let hash = 0x811c9dc5;
  for (const char of JSON.stringify(doc)) {
    hash ^= char.charCodeAt(0);
    hash = Math.imul(hash, 0x01000193) >>> 0;
  }
  const print = hash.toString(16).padStart(8, '0');
  fingerprints.set(doc, print);
  return print;
}
