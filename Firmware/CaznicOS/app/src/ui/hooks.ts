/** Derived selectors used across screens. Kept here so the derivations are written once. */
import { useEffect, useMemo, useState } from 'react';
import { useStore } from '../state/store';
import { hasErrors } from '../model/validate';
import { run, type CommandName, type InputOf, type OutputOf } from '../api';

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

export interface Query<T> {
  data: T | undefined;
  error: string | null;
  loading: boolean;
  reload(): void;
}

/**
 * Runs a read-only command when mounted, again when its input or `key` changes, and on `reload()`. For panels that
 * show a command's answer (firmware versions, the driver library); errors are shown inline, not as toasts.
 */
export function useQuery<N extends CommandName>(name: N, input: InputOf<N>, key: unknown = null): Query<OutputOf<N>> {
  const [state, setState] = useState<{ data: OutputOf<N> | undefined; error: string | null; loading: boolean }>({ data: undefined, error: null, loading: true });
  const [tick, setTick] = useState(0);
  const inputKey = JSON.stringify(input);
  useEffect(() => {
    let current = true;
    setState((s) => ({ ...s, loading: true }));
    run(name, JSON.parse(inputKey) as InputOf<N>).then(
      (data) => current && setState({ data, error: null, loading: false }),
      (error: unknown) => current && setState({ data: undefined, error: (error as Error).message, loading: false }),
    );
    return () => {
      current = false;
    };
  }, [name, inputKey, key, tick]);
  return { ...state, reload: () => setTick((t) => t + 1) };
}
