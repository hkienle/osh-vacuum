/**
 * Settings (proposal §5, PLAN §7.7): the configuration's settings and the vacuum's hardware facts.
 *
 * - **Use:** the parameters the configuration pinned. A change is a set value: it runs at once, is stored on the
 *   device at once for the active configuration, and never changes the configuration (`settings.reset` brings the
 *   configuration's value back, `settings.use_as_default` copies set values into the working graph for Apply).
 *   Firmware without set values (no "values" in its caps) gets the older behaviour: the change edits the working graph.
 * - **My vacuum:** the hardware profile, values of parameters marked `hardware` (motor signal, LED count, battery
 *   cells …). Device-wide, stored at once; a configuration carries one only as an override.
 */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { commitEdit } from '../edit';
import { Empty, ParamValueInput, follow } from './common';
import { getSession, type DeviceSession } from '../../device/session';
import { getState, patch } from '../../state/store';
import { AppError } from '../../protocol/errors';
import { deriveHardware, deriveSettings, pendingPin, settable, type HardwareField, type SettingField } from '../../model/settings';
import { setParams, findNode } from '../../model/graph';
import { hasErrors, paramIssue } from '../../model/validate';
import { HardwareResult, ValuesResult, type ConfigDoc, type ParamDesc, type ParamValue } from '../../protocol/messages';

const SettingKey = z.string().describe('"<module>.<parameter>", e.g. "speed.levels"');
const HardwareKey = z.string().describe('"<module type>.<parameter>", e.g. "motor.protocol" or "led_strip.count"');

/** The session when the device keeps set values; null when Settings edits the working graph (old firmware, offline). */
function valuesSession(): DeviceSession | null {
  const session = getSession();
  return session?.hasValues && getState().connection.status === 'ready' ? session : null;
}

/** Checks set values against the pins and sends them to the device (values.set), which stores them a moment later. */
async function sendValues(session: DeviceSession, values: Record<string, ParamValue>): Promise<void> {
  requireControl();
  const doc = getState().graph.doc;
  for (const [key, value] of Object.entries(values)) {
    const { param } = pinnedSetting(doc, key);
    refusePendingPin(doc, key);
    const issue = paramIssue(param, value);
    if (issue) throw new AppError('bad_args', `${key}: ${issue}`);
  }
  const result = await session.client.request('values.set', { values }, { schema: ValuesResult });
  storeValues(result);
}

function requireValuesSession(): DeviceSession {
  const session = valuesSession();
  if (session) return session;
  if (!getSession()) throw new AppError('disconnected', 'Settings are stored on the device: connect one first (or use the simulator).');
  if (getState().connection.status !== 'ready') throw new AppError('disconnected', 'Reconnecting… Settings can be changed again once the device is back.');
  throw new AppError('unsupported', 'This firmware keeps no set values; update it, or change the configuration with graph_set_params.');
}

/**
 * Refuses a setting pinned only in the unsaved changes: the configuration the device runs does not pin it, so the
 * device would refuse its set value (or keep it for the wrong configuration). Checked before anything is sent.
 */
function refusePendingPin(doc: ConfigDoc, key: string): void {
  if (!pendingPin(doc, getState().configs.stored, key)) return;
  const field = deriveSettings(doc, getState().catalog.index).flatMap((g) => g.fields).find((f) => f.key === key);
  throw new AppError('bad_args', `${field?.label ?? key} is new in the unsaved changes: Apply first, then change it`, {
    hint: 'Apply (configs_save) stores the configuration with this setting; after that it can be changed here.',
  });
}

function requireControl(): void {
  if (!getState().device.hello?.control) throw new AppError('busy', 'Another app controls this device.');
}

function describeParam(param: ParamDesc) {
  return {
    type: param.type,
    ...(param.min !== undefined ? { min: param.min } : {}),
    ...(param.max !== undefined ? { max: param.max } : {}),
    ...(param.step !== undefined ? { step: param.step } : {}),
    ...(param.unit ? { unit: param.unit } : {}),
    ...(param.options ? { options: param.options } : {}),
    ...(param.info ? { info: param.info } : {}),
  };
}

function settingOut(field: SettingField, pending: boolean) {
  return {
    key: field.key,
    label: field.label,
    value: field.value,
    default: field.configured,
    ...(field.set ? { set: true } : {}),
    ...(pending ? { pending: 'new in the unsaved changes: changeable after Apply (configs_save)' } : {}),
    ...(field.settable ? {} : { fixed: field.param.hardware ? 'hardware fact: change it with hardware_set' : 'changes the structure: change it in the configuration' }),
    ...describeParam(field.param),
  };
}

function hardwareOut(field: HardwareField) {
  return {
    key: field.key,
    label: field.param.name,
    value: field.value,
    ...(field.stored ? {} : { default: true }),
    ...(field.overrides.length ? { overridden_by: field.overrides.map((o) => ({ module: o.node, value: o.value })) } : {}),
    ...describeParam(field.param),
  };
}

/** The pinned setting `key` of the working graph; throws with a reason the person (or AI) can act on. */
function pinnedSetting(doc: ConfigDoc, key: string): { node: string; param: ParamDesc } {
  const [nodeId, paramId] = splitKey(key);
  const node = findNode(doc, nodeId);
  if (!node) throw new AppError('not_found', `No module "${nodeId}"`);
  const param = getState().catalog.index.param(node.type, paramId);
  if (!param) throw new AppError('not_found', `"${nodeId}" has no parameter "${paramId}"`);
  if (param.hardware) throw new AppError('bad_args', `${key} is a fact of the vacuum: change it with hardware_set (My vacuum)`);
  if (!doc.settings?.some((pin) => pin.node === nodeId && pin.param === paramId)) {
    throw new AppError(
      'bad_args',
      `${key} is not one of the configuration's settings (pin it with graph_pin_settings and store that with configs_save before setting it, or change the configuration with graph_set_params)`,
    );
  }
  if (!settable(param)) throw new AppError('bad_args', `${key} changes the configuration's structure: change it with graph_set_params`);
  return { node: nodeId, param };
}

function splitKey(key: string): [string, string] {
  const dot = key.indexOf('.');
  if (dot < 1 || dot === key.length - 1) throw new AppError('bad_args', `"${key}" must look like "module.parameter"`);
  return [key.slice(0, dot), key.slice(dot + 1)];
}

/** Older firmware: a setting is a value of the working graph (preview, Apply stores it). */
function setInGraph(values: Record<string, ParamValue>) {
  const entries = Object.entries(values);
  let doc: ConfigDoc = getState().graph.doc;
  for (const [key, value] of entries) {
    const [nodeId, paramId] = splitKey(key);
    const node = findNode(doc, nodeId);
    if (!node) throw new AppError('not_found', `No module "${nodeId}"`);
    const param = getState().catalog.index.param(node.type, paramId);
    if (!param) throw new AppError('not_found', `"${nodeId}" has no parameter "${paramId}"`);
    const issue = paramIssue(param, value);
    if (issue) throw new AppError('bad_args', `${key}: ${issue}`);
    doc = setParams(doc, getState().catalog.index, nodeId, { [paramId]: value });
  }
  const [first] = entries;
  const [node, param] = splitKey(first![0]);
  const problems = commitEdit(doc, entries.length === 1 ? { kind: 'param', node, param, value: first![1] } : { kind: 'structure' });
  return { ok: !hasErrors(problems), stored: false, problems };
}

function storeValues(result: z.output<typeof ValuesResult>): void {
  patch('device', { values: { cfg: result.cfg ?? getState().device.values?.cfg ?? getState().configs.active, values: result.values } });
}

export const settingsCommands = {
  get: defineCommand({
    name: 'settings.get',
    title: 'Read the settings',
    description:
      'The settings of the running configuration (the parameters it pinned), grouped by module: value (with set values), default (the configuration\'s value), whether a set value replaces it, ranges and units.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async () => {
      const { graph, catalog, device, configs } = getState();
      const groups = deriveSettings(graph.doc, catalog.index, device.values?.values);
      return {
        configuration: configs.active ?? graph.doc.id,
        stored_on_device: Boolean(valuesSession()),
        groups: groups.map((g) => ({
          module: g.node,
          title: g.title,
          fields: g.fields.map((f) => settingOut(f, Boolean(valuesSession()) && pendingPin(graph.doc, configs.stored, f.key))),
        })),
      };
    },
  }),

  set: defineCommand({
    name: 'settings.set',
    title: 'Change settings',
    description:
      'Changes settings, keyed "module.parameter". They take effect at once and are stored on the device for the running configuration, without changing the configuration itself (settings_reset undoes them). Only parameters the configuration pinned as settings; a pin that is new in the unsaved changes (settings_get: pending) works after Apply.',
    input: z.object({ values: z.record(SettingKey, ParamValueInput).describe('e.g. {"speed.levels": [40, 70, 100]}') }),
    needs: 'none',
    run: async (ctx, input) => {
      if (!Object.keys(input.values).length) return { ok: true, stored: false, problems: [] };
      follow(ctx, 'settings');
      const session = valuesSession();
      if (!session) {
        if (getState().device.values) requireValuesSession();  // connected before: read-only until it is back
        return setInGraph(input.values);
      }
      await sendValues(session, input.values);
      return { ok: true, stored: true, problems: [] };
    },
    summarize: (input) => Object.entries(input.values).map(([k, v]) => `${k} = ${JSON.stringify(v)}`).join(', '),
    describe: (input, _result, names) =>
      Object.entries(input.values)
        .map(([k, v]) => `${names.ref(k)} = ${names.value(k, v)}`)
        .join(', '),
  }),

  drag: defineCommand({
    name: 'settings.drag',
    title: 'Change a setting while dragging',
    description: 'settings.set for each step of a slider drag: takes effect on the device at once, without an activity entry. The drag ends with settings.set. Without a device it does nothing.',
    input: z.object({ values: z.record(SettingKey, ParamValueInput) }),
    needs: 'none',
    mcp: false,
    log: 'never',
    run: async (_ctx, input) => {
      const session = valuesSession();
      if (session && Object.keys(input.values).length) await sendValues(session, input.values);
      return {};
    },
  }),

  reset: defineCommand({
    name: 'settings.reset',
    title: 'Reset settings',
    description: 'Removes set values, so the configuration\'s own values run again. Without keys: all of them.',
    input: z.object({ keys: z.array(SettingKey).optional().describe('Settings to reset; all when left out') }),
    needs: 'control',
    run: async (ctx, input) => {
      const session = requireValuesSession();
      for (const key of input.keys ?? []) refusePendingPin(getState().graph.doc, key);
      follow(ctx, 'settings');
      const result = await session.client.request('values.reset', input.keys ? { keys: input.keys } : {}, { schema: ValuesResult });
      storeValues(result);
      return { values: result.values };
    },
    summarize: (input) => (input.keys ? input.keys.join(', ') : 'all'),
    describe: (input, _result, names) => (input.keys ? input.keys.map((k) => names.ref(k)).join(', ') : 'all settings'),
  }),

  useAsDefault: defineCommand({
    name: 'settings.use_as_default',
    title: 'Use settings as defaults',
    description:
      'Copies set values into the working configuration as its own values (Apply stores them, and then the set values are no longer needed). Without keys: all of them.',
    input: z.object({ keys: z.array(SettingKey).optional() }),
    needs: 'none',
    run: async (ctx, input) => {
      const values = getState().device.values?.values ?? {};
      const keys = input.keys ?? Object.keys(values);
      let doc = getState().graph.doc;
      const catalog = getState().catalog.index;
      const taken: string[] = [];
      for (const key of keys) {
        const value = values[key];
        if (value === undefined) throw new AppError('not_found', `${key} has no set value`);
        const [nodeId, paramId] = splitKey(key);
        if (!findNode(doc, nodeId) || !catalog.param(findNode(doc, nodeId)!.type, paramId)) continue;
        doc = setParams(doc, catalog, nodeId, { [paramId]: value });
        taken.push(key);
      }
      if (!taken.length) return { ok: true, taken };
      follow(ctx, 'configuration');
      const problems = commitEdit(doc, { kind: 'structure' });
      return { ok: !hasErrors(problems), taken, problems };
    },
    summarize: (input) => (input.keys ? input.keys.join(', ') : 'all'),
    describe: (input, _result, names) => (input.keys ? input.keys.map((k) => names.ref(k)).join(', ') : 'all settings'),
  }),

  hardwareGet: defineCommand({
    name: 'hardware.get',
    title: 'Read My vacuum',
    description:
      'The vacuum\'s hardware facts (motor signal, LED count, battery cells …), the same for every configuration, by module type. "default": nothing stored, the default applies. "overridden_by": modules of the configuration that set their own value.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async () => {
      const { graph, catalog } = getState();
      return {
        stored_on_device: Boolean(valuesSession()),
        groups: deriveHardware(graph.doc, catalog.index).map((g) => ({
          type: g.type,
          title: g.title,
          modules_in_configuration: g.used,
          fields: g.fields.map(hardwareOut),
        })),
      };
    },
  }),

  hardwareSet: defineCommand({
    name: 'hardware.set',
    title: 'Change My vacuum',
    description:
      'Changes hardware facts, keyed "<module type>.<parameter>" (see hardware_get); null goes back to the default. Stored on the device at once and used by every configuration that does not override it; the running configuration restarts with them.',
    input: z.object({ values: z.record(HardwareKey, ParamValueInput.nullable()).describe('e.g. {"motor.protocol": "servo", "led_strip.count": 24}') }),
    needs: 'control',
    run: async (ctx, input) => {
      const session = requireValuesSession();
      const catalog = getState().catalog.index;
      for (const [key, value] of Object.entries(input.values)) {
        const [type, paramId] = splitKey(key);
        const param = catalog.param(type, paramId);
        if (!param?.hardware) throw new AppError('bad_args', `"${key}" is no hardware fact (see hardware_get)`);
        const issue = value === null ? null : paramIssue(param, value);
        if (issue) throw new AppError('bad_args', `${key}: ${issue}`);
      }
      follow(ctx, 'settings');
      const result = await session.ownChange(async () => {
        const answer = await session.client.request('hw.set', { params: input.values }, { schema: HardwareResult });
        if (answer.g !== undefined) patch('graph', { generation: answer.g });
        return answer;
      });
      session.applyHardware(result.params);
      return { values: result.params };
    },
    summarize: (input) => Object.entries(input.values).map(([k, v]) => `${k} = ${JSON.stringify(v)}`).join(', '),
  }),
};
