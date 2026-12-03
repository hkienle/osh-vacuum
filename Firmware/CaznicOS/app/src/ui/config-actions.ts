/** Configuration actions shared by the header switcher and the device panel. */
import { act } from '../api';
import { isUnsaved } from '../api/commands/graph';
import { getState } from '../state/store';

/** Runs a stored configuration. The command itself asks first when that would drop unsaved changes. */
export async function switchConfiguration(id: string): Promise<void> {
  if (id === getState().configs.active && !isUnsaved()) return;
  await act('configs.activate', { id });
}
