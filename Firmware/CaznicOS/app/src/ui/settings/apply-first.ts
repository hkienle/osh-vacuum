/**
 * Settings pinned only in the unsaved changes. Pinning is a layout edit: during a preview the device compares a set
 * value with the pins of the stored active configuration (whose set values it keeps) and refuses one it does not pin
 * until Apply stores the configuration. Settings show these rows as "Apply first" instead of letting the change fail;
 * the rule is the app logic's (`pendingPin`, which `settings.set` checks too).
 */
import { useMemo } from 'react';
import { useStore } from '../../state/store';
import { pendingPin } from '../../model/settings';
import type { ConfigDoc } from '../../protocol/messages';

export function pinnedOnlyInUnsaved(doc: ConfigDoc, stored: ConfigDoc | null): Set<string> {
  const keys = (doc.settings ?? []).map((pin) => `${pin.node}.${pin.param}`);
  return new Set(keys.filter((key) => pendingPin(doc, stored, key)));
}

/** Keys ("<module>.<parameter>") of the settings that take set values only after Apply. */
export function useApplyFirst(): Set<string> {
  const doc = useStore((st) => st.graph.doc);
  const stored = useStore((st) => st.configs.stored);
  return useMemo(() => pinnedOnlyInUnsaved(doc, stored), [doc, stored]);
}

export const APPLY_FIRST = 'Apply first: this setting is new in the unsaved changes';
