/**
 * The inspector (PLAN §9.5, §9.6): what is selected, in full. Nothing selected shows the configuration; one module
 * shows its name, state, parameters (Main, then Expert) with the "show in Settings" flag, and its outputs; several
 * modules show what can be done to all of them.
 */
import { useEffect, useMemo, useState, type ReactNode } from 'react';
import { Copy, Trash, X } from 'lucide-react';
import s from './editor.module.css';
import { act, run } from '../../api';
import { useStore } from '../../state/store';
import { useLiveValue } from '../../state/live';
import { findNode, isPinned, sameValue } from '../../model/graph';
import { formatAddr, isCodeBlock, isCodeLogic, paramVisible, parseAddr, resolveParam } from '../../model/catalog';
import { setValueOf } from '../../model/settings';
import { formatValue } from '../../api/names';
import type { ConfigNode, DriverCode, DriverInfo, NodeTypeDescriptor, ParamDesc, ParamValue, PortDesc, SetValues } from '../../protocol/messages';
import { Badge, Button, Field, IconButton, PortGlyph, Screen, Select, TextField, Toggle, useScreenRenderer, type ScreenType, type ScreenView } from '../components';
import { ParamField } from '../params/ParamField';
import { useExpert, useHasControl, useOnline, useProblems } from '../hooks';
import { formatPortValue } from '../format';
import { CODE_ERRORS, NO_SOURCE, logicTiming } from '../strings';
import { usePlatform } from '../platform-context';
import { libraryPackageBySha } from '../../device/drivers';
import { formatBytes, shortSha, type PackageBundle } from '../../device/package';
import { CategoryGlyph, CustomMark } from './CategoryGlyph';
import { SourceDialog } from './SourceView';
import { CATEGORY_LABEL, addressClash, connectedInputs, connectedOutputs, resourceLabel, type AddressClash } from './graph-view';
import { parsePortRef, visiblePorts } from '../../model/ports';
import { inputItems, stateLabel, stateTone } from './NodeView';
import { connectCandidates, portLabel } from './ContextMenu';
import { completeWire } from './wire-drag';
import { renameModule, setNodeParams } from './set-params';

const ICON = { size: 14, strokeWidth: 1.5 };
const NODE_ID_RULE = /^[a-z][a-z0-9_]{0,15}$/;

export function Inspector() {
  const selection = useStore((st) => st.graph.selection);
  return (
    <aside className={s.inspector} aria-label="Inspector">
      {selection.length === 0 && <ConfigurationInfo />}
      {selection.length === 1 && <ModuleInspector id={selection[0]!} />}
      {selection.length > 1 && <MultiSelection ids={selection} />}
    </aside>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Nothing selected: the configuration

function ConfigurationInfo() {
  const doc = useStore((st) => st.graph.doc);
  const expert = useExpert();
  const problems = useProblems();
  const errors = problems.filter((p) => p.severity === 'error').length;
  return (
    <>
      <section className={s.section}>
        <h2 className={`label ${s.sectionHead}`}>Configuration</h2>
        <Field label="Name">
          <TextField value={doc.name} maxLength={40} onChange={(name) => name.trim() && void act('graph.rename_config', { name: name.trim() })} aria-label="Configuration name" />
        </Field>
        <Field label="Note" info="A line about what this configuration does. Shown in the configuration list.">
          <TextField value={doc.note ?? ''} maxLength={200} placeholder="What it does" onChange={(note) => void act('graph.rename_config', { name: doc.name, note })} aria-label="Note" />
        </Field>
      </section>
      <DeviceMenu />
      <section className={s.section}>
        <dl className={s.facts}>
          <Fact label="Modules" value={doc.nodes.length} />
          <Fact label="Wires" value={doc.links.length} />
          <Fact label="In Settings" value={doc.settings?.length ?? 0} />
          <Fact label="Problems" value={problems.length ? `${errors} errors · ${problems.length - errors} warnings` : 'none'} />
          {expert && <Fact label="Id" value={doc.id} />}
        </dl>
      </section>
      <section className={s.section}>
        <p className={s.summary}>Select a module to see and change its parameters.</p>
      </section>
    </>
  );
}

/**
 * The device menu (PLUS + MINUS held 2 s): on or off, and on which display. Shown with a display in the configuration,
 * and whenever the menu names a display, so a name that is no display of this configuration (any more) can be seen and
 * cleared.
 */
function DeviceMenu() {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const displays = doc.nodes.filter((n) => catalog.get(n.type)?.driver?.display);
  const chosen = doc.menu ? doc.menu.display : undefined;
  if (displays.length === 0 && !chosen) return null;
  const on = doc.menu !== false;
  const stale = chosen !== undefined && !displays.some((n) => n.id === chosen);
  const options = [
    { value: '', label: 'The first display' },
    ...displays.map((n) => ({ value: n.id, label: catalog.title(n) })),
    ...(stale ? [{ value: chosen, label: `"${chosen}": no display here` }] : []),
  ];
  return (
    <section className={s.section} aria-label="Device menu">
      <Field label="Device menu" info="Hold PLUS and MINUS for 2 s: the display shows the Settings, PLUS and MINUS move, TRIG changes a value. The motor stays off meanwhile.">
        <Toggle on={on} onChange={(next) => void act('graph.set_menu', { on: next, display: next ? (chosen ?? null) : null })} aria-label="Device menu" />
      </Field>
      {on && (displays.length > 1 || chosen !== undefined) && (
        <Field label="On display">
          <Select value={chosen ?? ''} options={options} onChange={(display) => void act('graph.set_menu', { on: true, display: display || null })} aria-label="Menu display" />
        </Field>
      )}
      {on && stale && <p className={s.problemLine} data-severity="warning">The menu opens on the first display: "{chosen}" is no display of this configuration.</p>}
    </section>
  );
}

function Fact({ label, value }: { label: string; value: string | number }) {
  return (
    <>
      <dt className="label">{label}</dt>
      <dd>{value}</dd>
    </>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// One module

function ModuleInspector({ id }: { id: string }) {
  const node = useStore((st) => findNode(st.graph.doc, id));
  const descriptor = useStore((st) => (node ? st.catalog.index.get(node.type) : undefined));
  if (!node) return null;
  if (!descriptor) {
    return (
      <section className={s.section}>
        <h2 className="title">{node.ui?.label ?? node.id}</h2>
        <p className={s.problemLine}>Unknown type "{node.type}". Install its driver or remove the module.</p>
        <ModuleActions ids={[id]} />
      </section>
    );
  }
  return (
    <>
      <ModuleHead node={node} descriptor={descriptor} />
      <ModuleParams node={node} descriptor={descriptor} />
      {descriptor.driver?.display && <DisplayPreview node={node} size={descriptor.driver.display} />}
      <ModuleWires node={node} descriptor={descriptor} />
      <section className={s.section}>
        <ModuleActions ids={[id]} />
      </section>
    </>
  );
}

function ModuleHead({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const expert = useExpert();
  const status = useStore((st) => st.device.nodeStatus[node.id]);
  const problems = useProblems().filter((p) => p.node === node.id);
  const title = node.ui?.label ?? descriptor.name;

  const rename = (label: string) => {
    const trimmed = label.trim();
    if (trimmed) void renameModule(node.id, trimmed, expert);
  };

  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <span className={s.inspectorTitle}>
          <CategoryGlyph category={descriptor.category} />
          <h2 className="title">{title}</h2>
          {isCodeBlock(descriptor) && <CustomMark />}
        </span>
        {status && status.state !== 'ok' && <Badge tone={stateTone(status)}>{stateLabel(status)}</Badge>}
      </div>
      <p className={s.summary}>{descriptor.summary}</p>
      {status?.state === 'error' && status.err && CODE_ERRORS[status.err.code] && <p className={s.problemLine}>{CODE_ERRORS[status.err.code]!.text}</p>}
      {isCodeLogic(descriptor) && descriptor.driver?.code?.period_ms !== undefined && <p className={s.summary}>It {logicTiming(descriptor.driver.code.period_ms)}.</p>}
      {problems.map((p, i) => (
        <p key={i} className={s.problemLine} data-severity={p.severity}>
          {p.msg}
        </p>
      ))}
      <Field label="Name">
        <TextField value={title} maxLength={40} onChange={rename} aria-label="Module name" />
      </Field>
      {expert && (
        <Field label="Id" info="Used in wires, expressions and over MCP. Wires and settings follow a change.">
          <TextField
            value={node.id}
            maxLength={16}
            validate={(v) => (NODE_ID_RULE.test(v) ? null : 'a–z, 0–9 and _, starting with a letter')}
            onChange={(next) => void act('graph.rename_node', { node: node.id, id: next })}
            aria-label="Module id"
          />
        </Field>
      )}
      {expert && <ModuleFacts node={node} descriptor={descriptor} />}
    </section>
  );
}

function ModuleFacts({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const status = useStore((st) => st.device.nodeStatus[node.id]);
  const catalog = useStore((st) => st.catalog.index);
  const resources = catalog.resources(node);
  return (
    <dl className={s.facts}>
      <Fact label="Type" value={`${descriptor.type} · rev ${descriptor.rev}`} />
      <Fact label="Kind" value={CATEGORY_LABEL[descriptor.category]} />
      {descriptor.driver && <Fact label="Driver" value={`${descriptor.driver.id} ${descriptor.driver.version}`} />}
      {status?.period_ms !== undefined && <Fact label="Period" value={`${status.period_ms} ms`} />}
      {resources.length > 0 && <Fact label="Uses" value={resources.map(resourceLabel).join(', ')} />}
      {descriptor.driver?.code && <CodeFacts nodeId={node.id} name={descriptor.name} driver={descriptor.driver} code={descriptor.driver.code} />}
    </dl>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Code blocks (Expert)

/** How often the inspector asks for limit use while a code block is shown: the device keeps the last 10 s. */
const USE_REFRESH_MS = 3000;

/**
 * A code block's module (proposal §1.0, Expert only): where it runs, its size and build, what its polls and writes used
 * over the last 10 s against the device's budgets, and its source when this computer has exactly that build.
 */
function CodeFacts({ nodeId, name, driver, code }: { nodeId: string; name: string; driver: DriverInfo; code: DriverCode }) {
  const use = useStore((st) => st.device.nodeStatus[nodeId]?.code);
  const budgets = useStore((st) => st.device.hello?.code?.budgets);
  const online = useOnline();
  useRefreshUse(online);
  const budget = budgets?.drv_poll;
  return (
    <>
      <Fact label="Code" value={code.backend === 'native' ? 'native, built into the firmware' : 'WebAssembly'} />
      {code.backend === 'wasm' && <Fact label="Size" value={formatBytes(code.bytes)} />}
      {code.sha256 && <Fact label="Build" value={`${driver.version} · ${shortSha(code.sha256)}`} />}
      {code.backend === 'wasm' && use && budget && <Fact label="Limit use" value={limitUse(use, budget)} />}
      <dt className="label">Source</dt>
      <dd>
        <ViewSource id={driver.id} name={name} sha256={code.sha256} />
      </dd>
    </>
  );
}

/** "12 % of 2,000,000 instructions · 3 of 150 ms": the most a poll or write used, against one call's budget. */
function limitUse(use: { insns: number; host_ms: number }, budget: readonly [number, number]): string {
  const pct = Math.round((use.insns / budget[0]) * 100);
  return `${pct} % of ${budget[0].toLocaleString('en')} instructions · ${use.host_ms} of ${budget[1]} ms`;
}

/** Reads the module states again every few seconds while shown, so limit use stays current. */
function useRefreshUse(online: boolean): void {
  useEffect(() => {
    if (!online) return;
    const timer = setInterval(() => void run('drivers.refresh_use', {}).catch(() => undefined), USE_REFRESH_MS);
    return () => clearInterval(timer);
  }, [online]);
}

/** "View source" when the app's library has this exact build, else where to get it. */
function ViewSource({ id, name, sha256 }: { id: string; name: string; sha256: string }) {
  const platform = usePlatform();
  const [bundle, setBundle] = useState<PackageBundle | null | undefined>(undefined);
  const [open, setOpen] = useState(false);
  useEffect(() => {
    let current = true;
    void libraryPackageBySha(platform, id, sha256).then((found) => current && setBundle(found));
    return () => {
      current = false;
    };
  }, [platform, id, sha256]);
  if (bundle === undefined) return null;
  if (!bundle) return <span className={s.summary}>{NO_SOURCE}</span>;
  return (
    <>
      <Button size="s" onClick={() => setOpen(true)}>
        View source
      </Button>
      {open && <SourceDialog title={`${name} · source`} files={bundle.files} manifest={bundle.manifest} onClose={() => setOpen(false)} />}
    </>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Parameters

function ModuleParams({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const expert = useExpert();
  const catalog = useStore((st) => st.catalog.index);
  const doc = useStore((st) => st.graph.doc);
  const values = catalog.effectiveParams(node);
  const setValues = useStore((st) => st.device.values?.values);
  const online = useOnline();
  const control = useHasControl();
  const canReset = online && control;
  const wired = useMemo(() => wiredParams(descriptor, connectedInputs(doc.links, node.id)), [descriptor, doc.links, node.id]);
  const visible = descriptor.params.filter((p) => paramVisible(p, values));
  // Simple mode hides the I2C address, except while it clashes: then it is the one thing to change.
  const clash = expert ? null : addressClash(doc, catalog, node.id);
  const address = clash ? visible.find((p) => p.type === 'addr' && p.expert) : undefined;
  const main = [...(address ? [address] : []), ...visible.filter((p) => !p.expert)];
  const advanced = expert ? visible.filter((p) => p.expert) : [];
  if (main.length + advanced.length === 0) return null;

  const field = (raw: ParamDesc) => {
    const param = resolveParam(raw, values);
    if (clash && raw === address) return <AddressField key={param.id} node={node} param={param} value={values[param.id]} clash={clash} addresses={descriptor.driver?.i2c?.addr} />;
    return param.hardware ? (
      <HardwareParam key={param.id} node={node} param={param} value={values[param.id]} />
    ) : (
      <ParamField
        key={param.id}
        param={param}
        value={values[param.id]}
        stacked={param.type === 'expr' || param.type === 'num_list'}
        disabled={wired.has(param.id)}
        addresses={descriptor.driver?.i2c?.addr}
        pin={param.type === 'expr' ? undefined : { pinned: isPinned(doc, node.id, param.id), onToggle: () => void act('graph.toggle_pin', { node: node.id, param: param.id }) }}
        onChange={(value) => void setNodeParams(node.id, { [param.id]: value })}
        {...setValueProps(node.id, param, values[param.id], isPinned(doc, node.id, param.id) ? setValues : undefined, canReset)}
      />
    );
  };

  return (
    <>
      {main.length > 0 && (
        <section className={s.section} aria-label="Parameters">
          <h3 className={`label ${s.groupHead}`}>Parameters</h3>
          {main.map(field)}
        </section>
      )}
      {advanced.length > 0 && (
        <section className={s.section} aria-label="Expert parameters">
          <h3 className={`label ${s.groupHead}`}>Expert</h3>
          {advanced.map(field)}
        </section>
      )}
    </>
  );
}

/**
 * A pinned setting someone changed while using the vacuum (proposal §5.2): the field edits the configuration's
 * default, the note shows the set value that runs, with Use as default and Reset.
 */
function setValueProps(nodeId: string, param: ParamDesc, configured: ParamValue | undefined, setValues: SetValues | undefined, canReset: boolean) {
  const key = `${nodeId}.${param.id}`;
  const set = setValueOf(param, key, setValues);
  if (set === undefined || sameValue(set, configured)) return {};
  return {
    note: (
      <NoteActions text={`Default · set in Settings: ${formatValue(set, param)}`}>
        <Button size="s" onClick={() => void act('settings.use_as_default', { keys: [key] })}>
          Use as default
        </Button>
        <Button size="s" disabled={!canReset} onClick={() => void act('settings.reset', { keys: [key] })}>
          Reset
        </Button>
      </NoteActions>
    ),
  };
}

/**
 * A field's note with small buttons after it ("Only here", "Reset"). They sit under the control, not beside it, and
 * wrap onto a line of their own when the inspector is narrow.
 */
function NoteActions({ text, children }: { text: string; children: ReactNode }) {
  return (
    <span className={s.noteLine}>
      <span>{text}</span>
      <span className={s.noteActions}>{children}</span>
    </span>
  );
}

/**
 * The I2C address in Simple mode, shown while it clashes with another module's or a part of the device: a choice of
 * the addresses the board can be set to, with the name the driver gives each ("Address 0x41 (A0 bridged)").
 */
function AddressField({ node, param, value, clash, addresses }: { node: ConfigNode; param: ParamDesc; value: ParamValue | undefined; clash: AddressClash; addresses: readonly string[] | undefined }) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const choices = param.options?.length ? param.options : (addresses ?? []).map((a) => ({ v: a, label: a }));
  const options = choices.map((o) => {
    const hex = formatAddr(parseAddr(o.v));
    const named = o.label && o.label.toUpperCase() !== hex.toUpperCase() ? ` (${o.label})` : '';
    return { value: hex, label: `Address ${hex}${named}` };
  });
  const other = clash.with ? findNode(doc, clash.with) : undefined;
  const who = other ? `"${catalog.title(other)}"` : clash.addr === BOARD_SENSOR ? 'The current sensor on the board' : 'The I2C multiplexer';
  return (
    <Field
      label="Address"
      info="The I2C address the module's board is set to (solder jumpers or a switch on the board). Two devices on one cable need different addresses."
      note={`${who} answers at ${formatAddr(clash.addr)} too. Set this board to another address and choose it here.`}
    >
      <Select value={value === undefined ? undefined : formatAddr(parseAddr(value))} options={options} keepCase onChange={(v) => void setNodeParams(node.id, { [param.id]: v })} aria-label="I2C address" />
    </Field>
  );
}
const BOARD_SENSOR = 0x45;

/**
 * A fact of the vacuum (motor signal, LED count): its value comes from My vacuum and changing it there changes it for
 * every configuration. In Expert mode one configuration can override it; an override shows the profile's value.
 */
function HardwareParam({ node, param, value }: { node: ConfigNode; param: ParamDesc; value: ParamValue | undefined }) {
  const catalog = useStore((st) => st.catalog.index);
  const profileKnown = useStore((st) => st.device.hardware !== null);
  const expert = useExpert();
  const online = useOnline();
  const control = useHasControl();
  const [overriding, setOverriding] = useState(false);
  const key = `${node.type}.${param.id}`;
  const own = node.params?.[param.id];
  const profile = catalog.defaults(node.type)[param.id];
  const overridden = own !== undefined && !sameValue(own, profile);
  const stacked = param.type === 'num_list';
  const toConfig = (v: ParamValue) => void act('graph.set_params', { node: node.id, params: { [param.id]: v } });

  // Without a profile on the device (older firmware, offline before the first connection) the module keeps its own.
  if (!profileKnown) return <ParamField param={param} value={value} stacked={stacked} onChange={toConfig} note={online ? undefined : 'A fact of the vacuum: My vacuum keeps it once connected'} />;

  if (overridden || overriding) {
    return (
      <ParamField
        param={param}
        value={value}
        stacked={stacked}
        onChange={(v) => {
          toConfig(v);
          setOverriding(false);
        }}
        note={
          <NoteActions text={catalog.hardwareValue(node.type, param.id) === undefined ? 'Only here · Apply makes it the value of My vacuum' : `Only in this configuration · My vacuum: ${formatValue(profile, param)}`}>
            <Button
              size="s"
              onClick={() => {
                setOverriding(false);
                if (overridden && profile !== undefined) toConfig(profile);
              }}
            >
              Use My vacuum
            </Button>
          </NoteActions>
        }
      />
    );
  }
  const where = online ? 'My vacuum · every configuration' : 'My vacuum · connect to change';
  return (
    <ParamField
      param={param}
      value={value}
      stacked={stacked}
      disabled={!online || !control}
      onChange={(v) => void act('hardware.set', { values: { [key]: v } })}
      note={
        expert ? (
          <NoteActions text={where}>
            <Button size="s" onClick={() => setOverriding(true)}>
              Only here
            </Button>
          </NoteActions>
        ) : (
          where
        )
      }
    />
  );
}

/** Parameters that hold the value of an input which now has a wire: the wire wins, so they are shown disabled. */
function wiredParams(descriptor: NodeTypeDescriptor, connected: Set<string>): Set<string> {
  return new Set(descriptor.inputs.filter((p) => p.param && connected.has(p.id)).map((p) => p.param!));
}

// ---------------------------------------------------------------------------------------------------------------------
// Display preview

/** Example values for the slots of a screen: numbers, which most screen types show. */
const SAMPLE_SLOTS = ['23.5', '48', '7', '120'];
/** An example Trend: a slow wave over the last 30 s. */
const SAMPLE_TREND = Array.from({ length: 64 }, (_, i) => Math.round((50 + 30 * Math.sin(i / 8) + 10 * Math.sin(i / 3)) * 10) / 10);

/** Each screen the display shows, drawn as the device draws it, with example values. */
function DisplayPreview({ node, size }: { node: ConfigNode; size: { width: number; height: number } }) {
  const catalog = useStore((st) => st.catalog.index);
  const renderer = useScreenRenderer();
  const values = catalog.effectiveParams(node);
  const types = renderer?.screens(size.height) ?? [];
  const screens = [1, 2, 3, 4]
    .map((n) => ({ n, type: types.find((t) => t.id === String(values[`screen${n}`] ?? (n === 1 ? 'lines' : 'none'))) }))
    .filter((sc): sc is { n: number; type: ScreenType } => sc.type !== undefined);
  if (screens.length === 0) return null;
  return (
    <section className={s.section} aria-label="Preview">
      <h3 className={`label ${s.groupHead}`}>Preview</h3>
      <div className={s.screenPreviews}>
        {screens.map(({ n, type }) => (
          <figure key={n} className={s.screenPreview}>
            <Screen view={sampleView(type, n, values)} width={size.width} height={size.height} label={`Screen ${n}: ${type.name}, with example values`} />
            <figcaption className={s.summary}>{screens.length > 1 ? `${n} · ${type.name}` : type.name}</figcaption>
          </figure>
        ))}
      </div>
    </section>
  );
}

function sampleView(type: ScreenType, n: number, values: Record<string, ParamValue>): ScreenView {
  const decimals = Number(values['decimals'] ?? -1);
  return {
    on: true,
    scale: Number(values['text_size'] ?? 1) === 2 ? 2 : 1,
    mode: 'screen',
    screen: {
      type: type.id,
      slots: type.slots.map((name, i) => (type.id === 'lines' ? name : type.id === 'battery' ? '' : SAMPLE_SLOTS[i] ?? '')),
      bar: type.bar ? 64 : null,
      labels: String(values[`labels${n}`] ?? ''),
      icon: String(values[`icon${n}`] ?? 'temperature'),
      ...(decimals >= 0 ? { decimals } : {}),
      ...(type.id === 'trend' ? { trend: SAMPLE_TREND } : {}),
    },
  };
}

// ---------------------------------------------------------------------------------------------------------------------
// Outputs and actions

/**
 * The module's wires, the keyboard and screen-reader way to wire (proposal §9.1): each input has a Source (the outputs
 * that fit), a collecting input lists its sources and adds one more, each output lists where it goes and adds a target.
 */
function ModuleWires({ node, descriptor }: { node: ConfigNode; descriptor: NodeTypeDescriptor }) {
  const expert = useExpert();
  const links = useStore((st) => st.graph.doc.links);
  const catalog = useStore((st) => st.catalog.index);
  const values = catalog.effectiveParams(node);
  const linkedIn = connectedInputs(links, node.id);
  const items = inputItems(visiblePorts(descriptor.inputs, linkedIn, expert, values), linkedIn);
  const outputs = visiblePorts(descriptor.outputs, connectedOutputs(links, node.id), expert, values);
  return (
    <>
      {items.length > 0 && (
        <section className={s.section} aria-label="Inputs">
          <h3 className={`label ${s.groupHead}`}>Inputs</h3>
          <ul className={s.wires}>
            {items.map((item) =>
              item.kind === 'port' ? (
                <SourceRow key={item.port.id} nodeId={node.id} port={item.port} />
              ) : (
                <GroupSources key={item.name} nodeId={node.id} name={item.name} members={item.members} />
              ),
            )}
          </ul>
        </section>
      )}
      {outputs.length > 0 && (
        <section className={s.section} aria-label="Outputs">
          <h3 className={`label ${s.groupHead}`}>Outputs</h3>
          <ul className={s.wires}>
            {outputs.map((port) => (
              <OutputRow key={port.id} nodeId={node.id} port={port} />
            ))}
          </ul>
        </section>
      )}
    </>
  );
}

/** Radix Select needs a non-empty value for "nothing". */
const NOT_WIRED = '-';

function useCandidates(nodeId: string, portId: string, side: 'source' | 'target') {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  return useMemo(() => connectCandidates(doc, catalog, { node: nodeId, port: portId }, side, expert), [doc, catalog, nodeId, portId, side, expert]);
}

function SourceRow({ nodeId, port }: { nodeId: string; port: PortDesc }) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const candidates = useCandidates(nodeId, port.id, 'target');
  const ref = `${nodeId}.${port.id}`;
  const source = doc.links.find(([, t]) => t === ref)?.[0];
  const options = [
    { value: NOT_WIRED, label: 'Not wired' },
    ...(source && !candidates.some((c) => c.ref === source) ? [{ value: source, label: portLabel(doc, catalog, source, 'source') }] : []),
    ...candidates.map((c) => ({ value: c.ref, label: c.label })),
  ];
  return (
    <li className={s.wireRow}>
      <PortGlyph type={port.type} filled={Boolean(source)} />
      <span>{port.name}</span>
      <Select
        size="s"
        keepCase
        value={source ?? NOT_WIRED}
        options={options}
        aria-label={`Source of ${port.name}`}
        onChange={(from) => void (from === NOT_WIRED ? act('graph.disconnect', { to: ref }) : act('graph.connect', { from, to: ref }))}
      />
    </li>
  );
}

function GroupSources({ nodeId, name, members }: { nodeId: string; name: string; members: PortDesc[] }) {
  const doc = useStore((st) => st.graph.doc);
  const first = members[0]!;
  const candidates = useCandidates(nodeId, first.id, 'target');
  const wired = members.flatMap((m) => doc.links.filter(([, t]) => t === `${nodeId}.${m.id}`));
  const full = wired.length >= members.length;
  return (
    <li className={s.wireBlock}>
      <div className={s.wireRow}>
        <PortGlyph type={first.type} filled={wired.length > 0} />
        <span>{name}</span>
        <span className={s.wireNote}>
          {wired.length} of {members.length}
        </span>
      </div>
      <WireList links={wired} side="source" />
      <Select
        size="s"
        keepCase
        value={undefined}
        disabled={full}
        placeholder={full ? 'All inputs are wired' : 'Add a source…'}
        options={candidates.map((c) => ({ value: c.ref, label: c.label }))}
        aria-label={`Add a source to ${name}`}
        onChange={(from) => completeWire(parsePortRef(from)!, { node: nodeId, port: first.id }, null)}
      />
    </li>
  );
}

function OutputRow({ nodeId, port }: { nodeId: string; port: PortDesc }) {
  const value = useLiveValue(`${nodeId}.${port.id}`);
  const doc = useStore((st) => st.graph.doc);
  const candidates = useCandidates(nodeId, port.id, 'source');
  const ref = `${nodeId}.${port.id}`;
  const wired = doc.links.filter(([f]) => f === ref);
  const text = port.type === 'bool' ? (value === undefined || value === null ? '--' : value ? 'true' : 'false') : formatPortValue(value, port.decimals ?? 1);
  return (
    <li className={s.wireBlock} title={port.info}>
      <div className={s.wireRow}>
        <PortGlyph type={port.type} filled={wired.length > 0 || (port.type === 'bool' && value === true)} />
        <span>{port.name}</span>
        <span className="value">
          {text}
          {port.unit && value !== null && value !== undefined && <span className="unit">{port.unit}</span>}
        </span>
      </div>
      <WireList links={wired} side="target" />
      <Select
        size="s"
        keepCase
        value={undefined}
        placeholder="Goes to…"
        options={candidates.map((c) => ({ value: c.ref, label: c.replaces ? `${c.label} (replaces ${c.replaces})` : c.label }))}
        aria-label={`Connect ${port.name} to`}
        onChange={(to) => completeWire({ node: nodeId, port: port.id }, parsePortRef(to)!, null)}
      />
    </li>
  );
}

/** Wires of a port, each with a remove button: `side` names which end is listed (the other module's port). */
function WireList({ links, side }: { links: [string, string][]; side: 'source' | 'target' }) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  if (links.length === 0) return null;
  return (
    <ul className={s.wireList}>
      {links.map(([from, to]) => {
        const label = portLabel(doc, catalog, side === 'source' ? from : to, side);
        return (
          <li key={`${from}>${to}`}>
            <span>{side === 'source' ? `from ${label}` : `to ${label}`}</span>
            <IconButton size="s" label={`Remove the wire ${side === 'source' ? 'from' : 'to'} ${label}`} icon={<X {...ICON} />} onClick={() => void act('graph.disconnect', { to, from })} />
          </li>
        );
      })}
    </ul>
  );
}

function ModuleActions({ ids }: { ids: string[] }) {
  return (
    <div className={s.actions}>
      <Button size="s" onClick={() => void act('graph.duplicate_nodes', { nodes: ids })}>
        <Copy {...ICON} /> Duplicate
      </Button>
      <Button size="s" variant="danger" onClick={() => void act('graph.remove_nodes', { nodes: ids })}>
        <Trash {...ICON} /> Delete
      </Button>
    </div>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Several modules

function MultiSelection({ ids }: { ids: string[] }) {
  const catalog = useStore((st) => st.catalog.index);
  const doc = useStore((st) => st.graph.doc);
  const nodes = ids.map((id) => findNode(doc, id)).filter((n): n is ConfigNode => Boolean(n));
  return (
    <>
      <section className={s.section}>
        <h2 className="title">{nodes.length} modules</h2>
        <ul className={s.outputs}>
          {nodes.map((n) => (
            <li key={n.id}>
              <span>{catalog.title(n)}</span>
            </li>
          ))}
        </ul>
      </section>
      <section className={s.section}>
        <div className={s.actions}>
          <Button size="s" onClick={() => void act('graph.layout', { nodes: ids })}>
            Tidy
          </Button>
          <ModuleActions ids={ids} />
        </div>
      </section>
    </>
  );
}
