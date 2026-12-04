/**
 * Settings (proposal §5, PLAN §7.7): the configuration's pinned parameters with their set values, and the hardware
 * profile ("My vacuum").
 *
 * The Settings tab is not designed per configuration: it lists the parameters the configuration pinned (`settings`),
 * grouped by module in pin order, each described by the parameter's descriptor (type, range, unit, info). What a
 * person changes there is a set value: it replaces the configuration's value while it fits, and never changes the
 * configuration itself.
 */
import type { ConfigDoc, ConfigNode, NodeTypeDescriptor, ParamDesc, ParamValue, SetValues } from '../protocol/messages';
import { paramVisible, resolveParam, type CatalogIndex } from './catalog';
import { sameValue } from './graph';
import { paramIssue } from './validate';

export interface SettingField {
  /** "<node>.<param>". */
  key: string;
  node: string;
  param: ParamDesc;
  label: string;
  /** The value that runs: the set value, else the configuration's. */
  value: ParamValue | undefined;
  /** The configuration's value (its own, the hardware profile's or the descriptor's default). */
  configured: ParamValue | undefined;
  /** A set value replaces the configuration's value. */
  set: boolean;
  /** The parameter can take a set value (it changes live; no hardware fact, no expression). */
  settable: boolean;
}

export interface SettingGroup {
  node: string;
  title: string;
  fields: SettingField[];
}

/** True if a set value may replace this parameter (as the firmware's layersSettable). */
export function settable(param: ParamDesc): boolean {
  return !param.rebuild && !param.hardware && param.type !== 'expr';
}

/** The set value of a module's parameter if it would run: the parameter takes set values and the value fits. */
export function setValueOf(param: ParamDesc, key: string, values: SetValues | undefined): ParamValue | undefined {
  const value = values?.[key];
  return value !== undefined && settable(param) && !paramIssue(param, value) ? value : undefined;
}

/**
 * Groups the pinned parameters by module. Pins that point nowhere are skipped (validation reports them), and so are
 * parameters the module hides for its other values (`show_if`, e.g. the motor's ramps with the Xiaomi protocol).
 */
export function deriveSettings(doc: ConfigDoc, catalog: CatalogIndex, values?: SetValues): SettingGroup[] {
  const groups = new Map<string, SettingGroup>();
  const resolved = (doc.settings ?? []).flatMap((pin) => {
    const node = doc.nodes.find((n) => n.id === pin.node);
    const descriptor = node && catalog.get(node.type);
    const param = descriptor?.params.find((p) => p.id === pin.param);
    return node && descriptor && param && paramVisible(param, catalog.effectiveParams(node)) ? [{ pin, node, param }] : [];
  });
  // Lists without the module (the dashboard card) cannot tell three "Brightness" apart: those get the module's title.
  const shown = resolved.map(({ pin, param }) => pin.label ?? param.name);
  for (const { pin, node, param } of resolved) {
    const configured = catalog.effectiveParams(node);
    let group = groups.get(node.id);
    if (!group) {
      group = { node: node.id, title: catalog.title(node), fields: [] };
      groups.set(node.id, group);
    }
    const key = `${node.id}.${param.id}`;
    const set = setValueOf(param, key, values);
    group.fields.push({
      key,
      node: node.id,
      param: resolveParam(param, configured),
      label: pin.label ?? (shown.filter((text) => text === param.name).length > 1 ? `${group.title} · ${param.name}` : param.name),
      value: set ?? configured[param.id],
      configured: configured[param.id],
      set: set !== undefined,
      settable: settable(param),
    });
  }
  return [...groups.values()];
}

/**
 * True when the setting `key` ("<node>.<param>") is pinned only in the unsaved changes, not in the stored configuration
 * the device runs: the device takes no set value for it until Apply. The Settings tab marks such rows ("Apply first"),
 * and `settings.set` refuses them before sending anything. False without a stored configuration (nothing to compare).
 */
export function pendingPin(doc: ConfigDoc, stored: ConfigDoc | null, key: string): boolean {
  if (!stored) return false;
  const pins = (d: ConfigDoc) => (d.settings ?? []).some((pin) => `${pin.node}.${pin.param}` === key);
  return pins(doc) && !pins(stored);
}

/** Every parameter of every module, for the "Edit which settings appear" list (hardware facts live in My vacuum). */
export function allPinCandidates(doc: ConfigDoc, catalog: CatalogIndex): { node: string; title: string; params: ParamDesc[] }[] {
  return doc.nodes
    .map((node) => {
      const descriptor = catalog.get(node.type);
      return {
        node: node.id,
        title: catalog.title(node),
        params: (descriptor?.params ?? []).filter((p) => p.type !== 'expr' && !p.hardware),
      };
    })
    .filter((entry) => entry.params.length > 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// My vacuum

export interface HardwareField {
  /** "<type>.<param>". */
  key: string;
  type: string;
  param: ParamDesc;
  /** The profile's value, else the descriptor's default. */
  value: ParamValue | undefined;
  /** The profile holds a value (else the default applies). */
  stored: boolean;
  /** Modules of the configuration that carry their own value (an override of the profile). */
  overrides: { node: string; title: string; value: ParamValue }[];
}

export interface HardwareGroup {
  type: string;
  title: string;
  /** Modules of this type in the configuration. */
  used: number;
  fields: HardwareField[];
}

/**
 * The hardware profile by node type: every type with hardware parameters, those the configuration uses first. Fields
 * hidden by `show_if` (the motor's pulse lengths with PWM) follow the profile's own values.
 */
export function deriveHardware(doc: ConfigDoc, catalog: CatalogIndex): HardwareGroup[] {
  const groups: HardwareGroup[] = [];
  for (const descriptor of catalog.descriptors) {
    const params = catalog.hardwareParams(descriptor.type);
    if (!params.length) continue;
    const modules = doc.nodes.filter((n) => n.type === descriptor.type);
    const values = catalog.defaults(descriptor.type);
    groups.push({
      type: descriptor.type,
      title: hardwareTitle(descriptor),
      used: modules.length,
      fields: params
        .filter((param) => paramVisible(param, values))
        .map((param) => ({
          key: `${descriptor.type}.${param.id}`,
          type: descriptor.type,
          param,
          value: values[param.id],
          stored: catalog.hardwareValue(descriptor.type, param.id) !== undefined,
          overrides: overridesOf(modules, param, values[param.id], catalog),
        })),
    });
  }
  return groups.sort((a, b) => Number(b.used > 0) - Number(a.used > 0));
}

/** Modules that set a hardware parameter to something other than the profile. */
function overridesOf(modules: ConfigNode[], param: ParamDesc, profile: ParamValue | undefined, catalog: CatalogIndex) {
  return modules
    .filter((n) => n.params?.[param.id] !== undefined && !sameValue(n.params[param.id], profile))
    .map((n) => ({ node: n.id, title: catalog.title(n), value: n.params![param.id]! }));
}

function hardwareTitle(descriptor: NodeTypeDescriptor): string {
  return descriptor.name;
}
