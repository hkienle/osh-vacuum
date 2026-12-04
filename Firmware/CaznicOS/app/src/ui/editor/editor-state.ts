/**
 * View state of the node canvas that only the canvas reads: the port under the pointer (its wires light up), the wire
 * picked up from an input, the wire a dragged module would go into or a dragged wire would replace, the open menus and
 * the module whose name is being edited. Kept out of the app store: none of it is part of the configuration or reaches the device.
 */
import { create } from 'zustand';
import type { AddMenuRequest } from './AddMenu';

/** What a context menu (right-click, long-press, the menu key) was opened on. */
export type MenuTarget =
  | { kind: 'canvas' }
  | { kind: 'module'; node: string }
  | { kind: 'port'; node: string; port: string; side: 'source' | 'target' }
  | { kind: 'wire'; from: string; to: string };

export interface MenuRequest {
  target: MenuTarget;
  client: { x: number; y: number };
}

interface EditorState {
  /** "node.port" and side of the port under the pointer. */
  hoverPort: { ref: string; side: 'source' | 'target' } | null;
  /** Id of the wire picked up from its input while it is dragged. */
  lifted: string | null;
  /** Id of the wire a module being dragged would be put into. */
  insertInto: string | null;
  /** Id of the wire the dragged wire would replace (dashed while it hovers there). */
  replacing: string | null;
  menu: MenuRequest | null;
  /** The add menu: from +, A, a double-click, a wire dropped on empty canvas, or "Insert module" on a wire. */
  addMenu: AddMenuRequest | null;
  /** Module whose name is edited on the canvas (from the context menu). */
  renaming: string | null;
}

export const useEditor = create<EditorState>()(() => ({
  hoverPort: null,
  lifted: null,
  insertInto: null,
  replacing: null,
  menu: null,
  addMenu: null,
  renaming: null,
}));

export const setEditor = (next: Partial<EditorState>): void => useEditor.setState(next);
