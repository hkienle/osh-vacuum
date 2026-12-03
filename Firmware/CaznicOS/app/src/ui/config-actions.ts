/** Configuration actions shared by the header switcher and the device panel. */
import { act } from '../api';
import { isUnsaved } from '../api/commands/graph';
import { askUser } from '../state/confirm';
import { getState } from '../state/store';

/** Runs a stored configuration; asks first when that would drop unsaved changes of the working graph. */
export async function switchConfiguration(id: string): Promise<void> {
  const { configs, graph } = getState();
  const unsaved = isUnsaved();
  if (id === configs.active && !unsaved) return;
  if (unsaved) {
    const ok = await askUser({
      title: 'Discard unsaved changes?',
      body: `The changes to "${graph.doc.name}" are not stored. Switching drops them.`,
      confirm: 'Discard and switch',
      danger: true,
    });
    if (!ok) return;
  }
  await act('configs.activate', { id });
}
