/**
 * Changing a module's parameters from the canvas or the inspector. A change that hides wired ports (`show_if`, e.g.
 * a display screen switched to a type with fewer slots) asks first and names the wires that go; they go in the same
 * step, so one undo brings both back (proposal §9.1 "Hidden ports").
 */
import { act } from '../../api';
import { getState } from '../../state/store';
import { askUser } from '../../state/confirm';
import { linksHiddenBy } from '../../model/wiring';
import type { ParamValue } from '../../protocol/messages';
import { portLabel } from './ContextMenu';
import { idFollowingLabel, idMayFollowLabel } from './graph-view';

/**
 * A new name for a module, from its title bar or the inspector. In Simple mode the id follows the label for a module
 * added in the unsaved changes; an applied module keeps its id (see `idMayFollowLabel`). Expert mode edits the id itself.
 */
export async function renameModule(node: string, label: string, expert: boolean): Promise<void> {
  const { graph, configs, device } = getState();
  const follow = !expert && idMayFollowLabel(configs.stored, graph.doc, node, device.values?.values) ? idFollowingLabel(graph.doc, node, label) : {};
  await act('graph.rename_node', { node, label, ...follow });
}

export async function setNodeParams(node: string, params: Record<string, ParamValue>): Promise<void> {
  const { doc } = getState().graph;
  const catalog = getState().catalog.index;
  const gone = linksHiddenBy(doc, catalog, node, params);
  if (gone.length === 0) {
    await act('graph.set_params', { node, params });
    return;
  }
  const names = gone.map(([from, to]) => `${portLabel(doc, catalog, from, 'source')} → ${portLabel(doc, catalog, to, 'target')}`);
  const ok = await askUser({
    title: gone.length === 1 ? 'Remove a wire?' : `Remove ${gone.length} wires?`,
    body: `This hides ports that have wires. ${gone.length === 1 ? 'This wire goes' : 'These wires go'}: ${names.join('; ')}.`,
    confirm: gone.length === 1 ? 'Change and remove it' : 'Change and remove them',
    requestedBy: 'you',
  });
  if (ok) await act('graph.set_params', { node, params, unlink_hidden: true });
}
