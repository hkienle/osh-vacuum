/**
 * Derives the Settings tab from a configuration (PLAN §7.7).
 *
 * The Settings tab is not designed per configuration: it lists the parameters the configuration pinned (`settings`),
 * grouped by module in pin order, each described by the parameter's descriptor (type, range, unit, info).
 */
import type { ConfigDoc, ParamDesc, ParamValue } from '../protocol/messages';
import { paramVisible, type CatalogIndex } from './catalog';

export interface SettingField {
  node: string;
  param: ParamDesc;
  label: string;
  value: ParamValue | undefined;
}

export interface SettingGroup {
  node: string;
  title: string;
  fields: SettingField[];
}

/**
 * Groups the pinned parameters by module. Pins that point nowhere are skipped (validation reports them), and so are
 * parameters the module hides for its other values (`show_if`, e.g. the motor's ramps with the Xiaomi protocol).
 */
export function deriveSettings(doc: ConfigDoc, catalog: CatalogIndex): SettingGroup[] {
  const groups = new Map<string, SettingGroup>();
  for (const pin of doc.settings ?? []) {
    const node = doc.nodes.find((n) => n.id === pin.node);
    const descriptor = node && catalog.get(node.type);
    const param = descriptor?.params.find((p) => p.id === pin.param);
    if (!node || !descriptor || !param) continue;
    const values = catalog.effectiveParams(node);
    if (!paramVisible(param, values)) continue;
    let group = groups.get(node.id);
    if (!group) {
      group = { node: node.id, title: catalog.title(node), fields: [] };
      groups.set(node.id, group);
    }
    group.fields.push({
      node: node.id,
      param,
      label: pin.label ?? param.name,
      value: values[param.id],
    });
  }
  return [...groups.values()];
}

/** Every parameter of every module, for the "Edit which settings appear" list. */
export function allPinCandidates(doc: ConfigDoc, catalog: CatalogIndex): { node: string; title: string; params: ParamDesc[] }[] {
  return doc.nodes
    .map((node) => {
      const descriptor = catalog.get(node.type);
      return {
        node: node.id,
        title: catalog.title(node),
        params: (descriptor?.params ?? []).filter((p) => p.type !== 'expr'),
      };
    })
    .filter((entry) => entry.params.length > 0);
}
