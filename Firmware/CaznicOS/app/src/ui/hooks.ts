/** Derived selectors used across screens. Kept here so the derivations are written once. */
import { useMemo } from 'react';
import { useStore } from '../state/store';
import { hasErrors } from '../model/validate';

/** The working graph differs from the stored active configuration. */
export function useUnsaved(): boolean {
  const doc = useStore((s) => s.graph.doc);
  const stored = useStore((s) => s.configs.stored);
  return useMemo(() => (stored ? JSON.stringify(doc) !== JSON.stringify(stored) : doc.nodes.length > 0), [doc, stored]);
}

/** All problems (local + device), errors first. */
export function useProblems() {
  const local = useStore((s) => s.graph.problems);
  const device = useStore((s) => s.graph.deviceProblems);
  return useMemo(() => {
    const seen = new Set<string>();
    const all = [...local, ...device].filter((p) => {
      const key = `${p.rule}|${p.node ?? ''}|${p.msg}`;
      if (seen.has(key)) return false;
      seen.add(key);
      return true;
    });
    return all.sort((a, b) => (a.severity === b.severity ? 0 : a.severity === 'error' ? -1 : 1));
  }, [local, device]);
}

export function useHasErrors(): boolean {
  return hasErrors(useProblems());
}

/** Connected and able to take commands (not reconnecting). */
export function useOnline(): boolean {
  return useStore((s) => s.connection.status === 'ready');
}

export function useExpert(): boolean {
  return useStore((s) => s.ui.mode === 'expert');
}

/** The device holds control (another app may have taken it). */
export function useHasControl(): boolean {
  return useStore((s) => Boolean(s.device.hello?.control));
}
