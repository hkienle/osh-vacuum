/**
 * Settings pinned only in the unsaved changes. Pinning is a layout edit: the device's preview never gets it, so it
 * refuses a set value for such a setting until Apply stores the configuration (it checks the pins of the graph it
 * runs). Settings show these rows as "Apply first" instead of letting the change fail.
 *
 * Derived here from the store until the app logic offers it: the pins of the working configuration that the stored
 * one lacks, while the two are the same configuration. A preview of another configuration (new, imported) went to
 * the device with its pins.
 */
import { useMemo } from 'react';
import { useStore } from '../../state/store';
import type { ConfigDoc } from '../../protocol/messages';

export function pinnedOnlyInUnsaved(doc: ConfigDoc, stored: ConfigDoc | null): Set<string> {
  if (!stored || stored.id !== doc.id) return new Set();
  const storedPins = new Set((stored.settings ?? []).map((pin) => `${pin.node}.${pin.param}`));
  return new Set((doc.settings ?? []).map((pin) => `${pin.node}.${pin.param}`).filter((key) => !storedPins.has(key)));
}

/** Keys ("<module>.<parameter>") of the settings that take set values only after Apply. */
export function useApplyFirst(): Set<string> {
  const doc = useStore((st) => st.graph.doc);
  const stored = useStore((st) => st.configs.stored);
  return useMemo(() => pinnedOnlyInUnsaved(doc, stored), [doc, stored]);
}

export const APPLY_FIRST = 'Apply first: this setting is new in the unsaved changes';
