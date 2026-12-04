/** Short notices at the bottom of the screen: results of actions and errors with what to do about them. */
import { create } from 'zustand';

export interface Toast {
  id: number;
  kind: 'info' | 'success' | 'error';
  title: string;
  detail?: string;
  /** Optional single action, e.g. "Undo". */
  action?: { label: string; run(): void };
}

interface ToastState {
  toasts: Toast[];
}

export const useToasts = create<ToastState>()(() => ({ toasts: [] }));

let seq = 0;
const LIFETIME_MS = { info: 3500, success: 2500, error: 7000 } as const;

export function toast(input: Omit<Toast, 'id'>): number {
  const id = ++seq;
  useToasts.setState((s) => ({ toasts: [...s.toasts.slice(-3), { ...input, id }] }));
  setTimeout(() => dismissToast(id), LIFETIME_MS[input.kind]);
  return id;
}

export function dismissToast(id: number): void {
  useToasts.setState((s) => ({ toasts: s.toasts.filter((t) => t.id !== id) }));
}
