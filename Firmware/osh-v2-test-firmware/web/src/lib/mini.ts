import { useSyncExternalStore } from 'react';

/** Tiny observable value, for UI-only state outside the protocol store. */
export function createStore<T extends object>(init: T, onChange?: (v: T) => void) {
  let value = init;
  const subs = new Set<() => void>();
  const sub = (f: () => void) => {
    subs.add(f);
    return () => subs.delete(f);
  };
  return {
    get: () => value,
    set(patch: Partial<T>) {
      value = { ...value, ...patch };
      onChange?.(value);
      subs.forEach((f) => f());
    },
    use<R>(sel: (v: T) => R): R {
      return useSyncExternalStore(sub, () => sel(value));
    },
  };
}
