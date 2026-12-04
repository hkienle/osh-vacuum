/**
 * Unsaved edits that outlive the page (PLAN §7.4): a reload, closing the app or a dropped link must not cost the
 * person their work. The working graph is kept in the preferences as a draft per device and configuration while it
 * differs from the stored version, and comes back into the editor when that configuration is loaded again. A new
 * configuration the device does not store yet (never applied) comes back when the app connects to that device again.
 *
 * A restored draft is not sent to the device on its own: like after a reconnect, the editor shows it as "not on the
 * device yet" and Send puts it there. A draft ends when the person stores it (Apply), drops it (Revert, undo back to the
 * stored version, "Discard" when leaving the configuration) or carries the edits into another configuration (a new
 * one, a new id). The device switching configurations by itself ends none.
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

/** The preference key naming the configuration of the device's newest draft that the device does not store. */
export function newestDraftKey(device: string): string {
  return `draft-newest:${device}`;
}

/** Configurations whose unsaved edits the person dropped or stored elsewhere (see `releaseDraft`). */
const released = new Set<string>();

/**
 * The person let go of the unsaved edits of configuration `id` (Discard, Revert) or stored them under another id: its
 * draft ends when the editor leaves it. Without this, leaving a configuration keeps its draft.
 */
export function releaseDraft(id: string): void {
  released.add(id);
}

/**
 * Loads the draft of the configuration the editor just got from the device, if there is one with edits. With
 * `unstored` (on connecting), and when that configuration has none, the device's newest draft comes back instead if
 * its configuration is not stored on the device (a new one that was never applied). The draft is marked as not on the
 * device and a notice says it is back. Returns true when one was restored.
 */
export async function restoreDraft(prefs: Prefs, opts: { unstored?: boolean } = {}): Promise<boolean> {
  const { device, graph, configs, catalog } = getState();
  const owner = deviceOf(device.hello);
  if (!owner) return false;
  const read = async (id: string) => {
    const draft = parseDraft(await prefs.get<unknown>(draftKey(owner, id)).catch(() => undefined));
    return draft?.doc.id === id ? draft : null;
  };
  let draft = await read(graph.doc.id);
  if (draft && !hasUnsavedEdits(draft.doc, configs.stored)) draft = null;
  if (draft && JSON.stringify(draft.doc) === JSON.stringify(graph.doc)) return false; // the device still runs it
  let unstored = false;
  if (!draft && opts.unstored) {
    const newest = await prefs.get<unknown>(newestDraftKey(owner)).catch(() => undefined);
    if (typeof newest === 'string' && !configs.items.some((c) => c.id === newest)) {
      draft = await read(newest);
      unstored = Boolean(draft);
    }
  }
  if (!draft) return false;
  patch('graph', { doc: draft.doc, problems: validateConfig(draft.doc, catalog.index, device.hello?.limits), behind: true, deviceProblems: [], selection: [] });
  // A new configuration's edits did not start from the stored one, so "an older stored version" does not apply.
  const moved = !unstored && draft.base !== fingerprint(configs.stored);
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
  const pending = new Map<string, Draft | string | null>();
  let timer: ReturnType<typeof setTimeout> | undefined;
  /** What the last evaluation saw, to tell "dropped" and "left" apart from "just loaded". */
  let last: { device: string; id: string; unsaved: boolean } | null = null;
  /** The configuration last written as the device's newest draft of one it does not store. */
  let newest: string | null = null;

  const flush = () => {
    clearTimeout(timer);
    for (const [key, value] of pending) void prefs.set(key, value).catch(() => undefined);
    pending.clear();
  };
  const queue = (key: string, value: Draft | string | null) => {
    pending.set(key, value);
    clearTimeout(timer);
    timer = setTimeout(flush, SAVE_DELAY_MS);
  };
  const drop = (device: string, id: string) => {
    released.delete(id);
    queue(draftKey(device, id), null);
  };

  const evaluate = (state: AppState) => {
    const device = deviceOf(state.device.hello);
    if (state.connection.status !== 'ready' || !device) {
      last = null;
      return;
    }
    const { doc } = state.graph;
    const { stored, items } = state.configs;
    const unsaved = hasUnsavedEdits(doc, stored);
    // Between two configurations (the stored version is already the next one's): the draft stays as it was.
    const between = stored !== null && stored.id !== doc.id && items.some((c) => c.id === doc.id);
    if (unsaved && !between) {
      queue(draftKey(device, doc.id), { doc, base: fingerprint(stored), at: Date.now() });
      if (newest !== doc.id && !items.some((c) => c.id === doc.id)) queue(newestDraftKey(device), (newest = doc.id));
    }
    // Back to the stored version (Apply, Revert, undo): the draft is done.
    else if (!unsaved && last?.device === device && last.id === doc.id && last.unsaved) drop(device, doc.id);
    // Another configuration: the old one's draft ends if the person let it go, or the edits went on under the new id.
    if (last?.device === device && last.id !== doc.id && (released.has(last.id) || unsaved)) drop(device, last.id);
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
