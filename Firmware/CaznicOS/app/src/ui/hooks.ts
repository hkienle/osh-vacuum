/** Derived selectors used across screens. Kept here so the derivations are written once. */
import { useEffect, useMemo, useState } from 'react';
import { getState, useStore } from '../state/store';
import { hasErrors } from '../model/validate';
import { isUnsaved } from '../api/commands/graph';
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

interface ApplyInputs {
  online: boolean;
  control: boolean;
  unsaved: boolean;
  hasErrors: boolean;
  syncing: boolean;
}

/** Why Apply is not possible right now, or null when it is. One rule for the Apply button and ⌘S. */
export function applyBlocker(st: ApplyInputs): string | null {
  if (!st.online) return 'Not connected';
  if (!st.control) return 'Another app controls the device';
  if (!st.unsaved) return 'Everything is stored';
  if (st.hasErrors) return 'Fix the problems first';
  if (st.syncing) return 'Sending to the device…';
  return null;
}

/** `applyBlocker` for the current state, outside React (keyboard shortcut). */
export function applyBlockerNow(): string | null {
  const st = getState();
  return applyBlocker({
    online: st.connection.status === 'ready',
    control: Boolean(st.device.hello?.control),
    unsaved: isUnsaved(),
    hasErrors: hasErrors([...st.graph.problems, ...st.graph.deviceProblems]),
    syncing: st.graph.syncing,
  });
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
