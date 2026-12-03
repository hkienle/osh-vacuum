/**
 * Global keyboard shortcuts. Editor-specific keys (Delete, A, F, …) live in the editor; these work on every tab.
 *   ⌘/Ctrl+S  Apply        ⌘/Ctrl+Z  Undo        ⇧⌘/Ctrl+Shift+Z  Redo        1 / 2 / 3  Tabs
 */
import { useEffect } from 'react';
import { act } from '../../api';
import { getState } from '../../state/store';
import { applyBlockerNow } from '../hooks';

export function useShortcuts(): void {
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (isTyping(e.target)) return;
      const mod = e.metaKey || e.ctrlKey;
      const key = e.key.toLowerCase();
      if (mod && key === 's') {
        e.preventDefault();
        if (applyBlockerNow() === null) void act('configs.save', {});
      } else if (mod && key === 'z') {
        e.preventDefault();
        if (e.shiftKey ? getState().graph.canRedo : getState().graph.canUndo) void act(e.shiftKey ? 'graph.redo' : 'graph.undo', {});
      } else if (!mod && !e.altKey && ['1', '2', '3'].includes(key)) {
        const tab = (['dashboard', 'configuration', 'settings'] as const)[Number(key) - 1]!;
        void act('ui.navigate', { tab });
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);
}

/** Keys typed into a field are text, not shortcuts. */
export function isTyping(target: EventTarget | null): boolean {
  const el = target as HTMLElement | null;
  if (!el) return false;
  return el.isContentEditable || ['INPUT', 'TEXTAREA', 'SELECT'].includes(el.tagName) || el.getAttribute('role') === 'spinbutton';
}

/** The modifier as shown in shortcut hints: "⌘" on Apple platforms, "Ctrl+" elsewhere. */
export const MOD = typeof navigator !== 'undefined' && /Mac|iPhone|iPad/.test(navigator.userAgent) ? '⌘' : 'Ctrl+';
