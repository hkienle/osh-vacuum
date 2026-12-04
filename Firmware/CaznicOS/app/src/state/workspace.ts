/**
 * The workspace a reload would otherwise forget: the tab the person was on and the editor's view of each
 * configuration. Settings (Simple/Expert, theme, design, follow AI) are stored by their commands, unsaved graph edits
 * by device/drafts.ts.
 */
import type { Platform } from '../platform';
import { patch, useStore, type Tab } from './store';

type Prefs = Platform['prefs'];

/** The editor's pan and zoom. */
export interface CanvasView {
  x: number;
  y: number;
  zoom: number;
}

const TAB_KEY = 'ui.tab';
const VIEWS_KEY = 'editor.views';
const TABS: readonly Tab[] = ['dashboard', 'configuration', 'settings'];
/** Views of this many configurations are kept; the least recently used goes first. */
const MAX_VIEWS = 24;
const SAVE_DELAY_MS = 400;

let prefs: Prefs | null = null;
const views = new Map<string, CanvasView>();
let viewsTimer: ReturnType<typeof setTimeout> | undefined;

/** Reads the stored workspace into the store and the view memory. Called once, before the app renders. */
export async function restoreWorkspace(from: Prefs): Promise<void> {
  prefs = from;
  const [tab, stored] = await Promise.all([from.get<unknown>(TAB_KEY), from.get<unknown>(VIEWS_KEY)]);
  if (TABS.includes(tab as Tab)) patch('ui', { tab: tab as Tab });
  if (stored && typeof stored === 'object') {
    for (const [id, view] of Object.entries(stored)) if (isView(view)) views.set(id, view);
  }
}

/** Stores the visible tab whenever it changes. Returns a function that stops watching. */
export function watchWorkspace(): () => void {
  const unsubscribe = useStore.subscribe((state, prev) => {
    if (state.ui.tab !== prev.ui.tab) void prefs?.set(TAB_KEY, state.ui.tab).catch(() => undefined);
  });
  const flush = () => {
    if (viewsTimer !== undefined) saveViews();
  };
  window.addEventListener('pagehide', flush);
  return () => {
    unsubscribe();
    window.removeEventListener('pagehide', flush);
    flush();
  };
}

/** The last view of a configuration's canvas, or undefined (the editor then fits everything into view). */
export function viewOf(configId: string): CanvasView | undefined {
  return views.get(configId);
}

/** Remembers a configuration's canvas view (after panning or zooming) and stores it shortly after. */
export function rememberView(configId: string, view: CanvasView): void {
  views.delete(configId); // re-inserted last: the map's order is the order of use
  views.set(configId, { x: view.x, y: view.y, zoom: view.zoom });
  while (views.size > MAX_VIEWS) views.delete(views.keys().next().value!);
  clearTimeout(viewsTimer);
  viewsTimer = setTimeout(saveViews, SAVE_DELAY_MS);
}

function saveViews(): void {
  clearTimeout(viewsTimer);
  viewsTimer = undefined;
  void prefs?.set(VIEWS_KEY, Object.fromEntries(views)).catch(() => undefined);
}

function isView(value: unknown): value is CanvasView {
  if (!value || typeof value !== 'object') return false;
  const { x, y, zoom } = value as Record<string, unknown>;
  return [x, y, zoom].every((n) => typeof n === 'number' && Number.isFinite(n)) && (zoom as number) > 0;
}
