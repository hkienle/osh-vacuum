/**
 * Context menus of the canvas (proposal §9.1): right-click, a long-press on touch, or the menu key / Shift+F10.
 *   Wire: Remove, Insert module.  Port: Disconnect, Connect to….  Module: Duplicate, Rename, Disconnect all, Delete.
 *   Canvas: Add module, Paste, Tidy up.
 * Every entry is one command, so one undo step. "Connect to…" lists the ports that fit, the keyboard way to wire.
 */
import { useEffect, useMemo, useRef, useState, type KeyboardEvent } from 'react';
import { useReactFlow } from '@xyflow/react';
import s from './editor.module.css';
import { act } from '../../api';
import { getState, useStore } from '../../state/store';
import { formatPortRef, parsePortRef, visiblePorts, type PortRef } from '../../model/ports';
import { groupMembers, linkedInputs } from '../../model/wiring';
import type { ConfigDoc, PortDesc } from '../../protocol/messages';
import type { CatalogIndex } from '../../model/catalog';
import { copiedFragment } from './clipboard';
import { fitNow, inputDesc, outputDesc } from './graph-view';
import { setEditor, useEditor, type MenuRequest, type MenuTarget } from './editor-state';
import { completeWire, judge } from './wire-drag';
import { useInWindow } from './in-window';
import { ResultList, activeOption, optionId } from './ResultList';

type Point = { x: number; y: number };

// ---------------------------------------------------------------------------------------------------------------------
// What was clicked

/** The menu target under a DOM element: a port, a wire, a module or the canvas; null outside the canvas. */
export function menuTargetAt(el: Element | null): MenuTarget | null {
  const handle = el?.closest('.react-flow__handle');
  if (handle) {
    const node = handle.getAttribute('data-nodeid');
    const port = handle.getAttribute('data-handleid');
    if (node && port) return { kind: 'port', node, port, side: handle.classList.contains('source') ? 'source' : 'target' };
  }
  const edge = el?.closest('.react-flow__edge, [data-wire]');
  const id = edge?.getAttribute('data-wire') ?? edge?.getAttribute('data-id');
  if (id?.includes('>')) {
    const [from, to] = id.split('>') as [string, string];
    return { kind: 'wire', from, to };
  }
  const node = el?.closest('.react-flow__node')?.getAttribute('data-id');
  if (node) return { kind: 'module', node };
  return el?.closest('.react-flow') ? { kind: 'canvas' } : null;
}

export function openMenu(target: MenuTarget, client: Point): void {
  setEditor({ menu: { target, client }, addMenu: null });
}

/** "Insert module" on a wire: the add menu, filtered to modules that can sit in it. */
export function openInsertMenu(from: string, to: string, client: Point): void {
  const { doc } = getState().graph;
  const catalog = getState().catalog.index;
  const out = outputDesc(doc, catalog, from);
  const inp = inputDesc(doc, catalog, to);
  if (!out || !inp) return;
  setEditor({ menu: null, addMenu: { client, insert: { from, to, outType: out.type, inType: inp.type } } });
}

// ---------------------------------------------------------------------------------------------------------------------
// Names

/** "Speed › Value": the module's title and the port's name (a collecting input's member: "Inputs A"). */
export function portLabel(doc: ConfigDoc, catalog: CatalogIndex, ref: string, side: 'source' | 'target'): string {
  const parsed = parsePortRef(ref);
  const node = parsed && doc.nodes.find((n) => n.id === parsed.node);
  if (!parsed || !node) return ref;
  const port = side === 'source' ? catalog.output(node.type, parsed.port) : catalog.input(node.type, parsed.port);
  const name = port ? (port.group ? `${port.group} ${port.name}` : port.name) : parsed.port;
  return `${catalog.title(node)} › ${name}`;
}

// ---------------------------------------------------------------------------------------------------------------------
// "Connect to…": the ports a port can be wired to

export interface Candidate {
  /** The other end, "node.port". */
  ref: string;
  label: string;
  /** The wire it would replace, as "Module › Port". */
  replaces?: string | undefined;
}

/** Ports on other modules that fit `ref` without a loop; a collecting input is listed once. Sorted by name. */
export function connectCandidates(doc: ConfigDoc, catalog: CatalogIndex, ref: PortRef, side: 'source' | 'target', expert: boolean): Candidate[] {
  const own = side === 'source' ? outputDesc(doc, catalog, formatPortRef(ref)) : inputDesc(doc, catalog, formatPortRef(ref));
  if (!own) return [];
  const out: Candidate[] = [];
  for (const node of doc.nodes) {
    if (node.id === ref.node) continue;
    const descriptor = catalog.get(node.type);
    if (!descriptor) continue;
    const values = catalog.effectiveParams(node);
    if (side === 'source') {
      const linked = linkedInputs(doc, node.id);
      const seenGroups = new Set<string>();
      for (const port of visiblePorts(descriptor.inputs, linked, expert, values)) {
        const target = groupTarget(descriptor.inputs, port, linked, seenGroups);
        if (!target) continue;
        const to = { node: node.id, port: target.id };
        if (!judge(ref, to).ok) continue;
        const old = doc.links.find(([, t]) => t === formatPortRef(to));
        out.push({
          ref: formatPortRef(to),
          label: `${catalog.title(node)} › ${port.group ?? port.name}`,
          replaces: old ? portLabel(doc, catalog, old[0], 'source') : undefined,
        });
      }
    } else {
      const linked = new Set(doc.links.filter(([f]) => f.startsWith(`${node.id}.`)).map(([f]) => f.slice(node.id.length + 1)));
      for (const port of visiblePorts(descriptor.outputs, linked, expert, values)) {
        const from = { node: node.id, port: port.id };
        if (judge(from, ref).ok) out.push({ ref: formatPortRef(from), label: `${catalog.title(node)} › ${port.name}` });
      }
    }
  }
  return out.sort((a, b) => a.label.localeCompare(b.label));
}

/** A collecting input is offered once, as its first free input (or its first, when all are taken). */
function groupTarget(inputs: readonly PortDesc[], port: PortDesc, linked: Set<string>, seen: Set<string>): PortDesc | null {
  if (!port.group) return port;
  if (seen.has(port.group)) return null;
  seen.add(port.group);
  const members = groupMembers({ inputs }, port.id);
  return members.find((p) => !linked.has(p.id)) ?? members[0] ?? port;
}

// ---------------------------------------------------------------------------------------------------------------------
// The menu

interface Item {
  label: string;
  run(): void;
  disabled?: boolean;
  danger?: boolean;
}

export function ContextMenu() {
  const request = useEditor((st) => st.menu);
  if (!request) return null;
  return <MenuPanel key={`${request.client.x},${request.client.y}`} request={request} />;
}

function MenuPanel({ request }: { request: MenuRequest }) {
  const [picking, setPicking] = useState(false);
  const items = useMenuItems(request, () => setPicking(true));
  const close = () => setEditor({ menu: null });
  const ref = useRef<HTMLDivElement>(null);
  const at = useInWindow(ref, request.client);

  useEffect(() => {
    const onPointer = (e: PointerEvent) => !ref.current?.contains(e.target as Node) && setEditor({ menu: null });
    // Escape closes it wherever the focus is: a long press leaves the focus on the page, not in the menu.
    const onKey = (e: globalThis.KeyboardEvent) => e.key === 'Escape' && !ref.current?.contains(e.target as Node) && setEditor({ menu: null });
    window.addEventListener('pointerdown', onPointer, true);
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener('pointerdown', onPointer, true);
      window.removeEventListener('keydown', onKey);
    };
  }, []);

  return (
    <div ref={ref} className={s.addMenu} style={at} data-context-menu>
      {picking && request.target.kind === 'port' ? (
        <ConnectPicker target={request.target} onClose={close} />
      ) : (
        <MenuList label={menuLabel(request.target)} items={items} onClose={close} />
      )}
    </div>
  );
}

function menuLabel(target: MenuTarget): string {
  return { canvas: 'Canvas', module: 'Module', port: 'Port', wire: 'Wire' }[target.kind];
}

function MenuList({ label, items, onClose }: { label: string; items: Item[]; onClose(): void }) {
  const list = useRef<HTMLDivElement>(null);
  useEffect(() => {
    list.current?.querySelector<HTMLButtonElement>('[role="menuitem"]:not(:disabled)')?.focus();
  }, []);
  const onKeyDown = (e: KeyboardEvent) => {
    const buttons = [...(list.current?.querySelectorAll<HTMLButtonElement>('[role="menuitem"]:not(:disabled)') ?? [])];
    const at = buttons.indexOf(document.activeElement as HTMLButtonElement);
    if (e.key === 'ArrowDown') buttons[(at + 1) % buttons.length]?.focus();
    else if (e.key === 'ArrowUp') buttons[(at - 1 + buttons.length) % buttons.length]?.focus();
    else if (e.key === 'Escape' || e.key === 'Tab') onClose();
    else return;
    e.preventDefault();
    e.stopPropagation();
  };
  return (
    <div ref={list} role="menu" aria-label={label} className={s.menuList} onKeyDown={onKeyDown}>
      {items.map((item) => (
        <button
          key={item.label}
          type="button"
          role="menuitem"
          className={s.menuItem}
          data-danger={item.danger || undefined}
          disabled={item.disabled}
          onClick={() => {
            item.run();
          }}
        >
          {item.label}
        </button>
      ))}
    </div>
  );
}

/** The entries for what the menu was opened on. */
function useMenuItems(request: MenuRequest, startPicking: () => void): Item[] {
  const doc = useStore((st) => st.graph.doc);
  const flow = useReactFlow();
  const { target, client } = request;
  const done = (fn: () => unknown) => () => {
    setEditor({ menu: null });
    void fn();
  };
  switch (target.kind) {
    case 'wire':
      return [
        { label: 'Insert module', run: () => openInsertMenu(target.from, target.to, client) },
        { label: 'Remove', danger: true, run: done(() => act('graph.disconnect', { to: target.to, from: target.from })) },
      ];
    case 'port': {
      const ref = `${target.node}.${target.port}`;
      const links = doc.links.filter(([f, t]) => (target.side === 'source' ? f === ref : t === ref));
      return [
        {
          label: links.length > 1 ? `Disconnect ${links.length} wires` : 'Disconnect',
          disabled: links.length === 0,
          run: done(() => act('graph.remove', { links: links.map(([from, to]) => ({ from, to })) })),
        },
        { label: 'Connect to…', run: startPicking },
      ];
    }
    case 'module': {
      const links = doc.links.filter(([f, t]) => f.startsWith(`${target.node}.`) || t.startsWith(`${target.node}.`));
      return [
        { label: 'Duplicate', run: done(() => act('graph.duplicate_nodes', { nodes: [target.node] })) },
        { label: 'Rename', run: done(() => setEditor({ renaming: target.node })) },
        {
          label: 'Disconnect all',
          disabled: links.length === 0,
          run: done(() => act('graph.remove', { links: links.map(([from, to]) => ({ from, to })) })),
        },
        { label: 'Delete', danger: true, run: done(() => act('graph.remove_nodes', { nodes: [target.node] })) },
      ];
    }
    case 'canvas': {
      const fragment = copiedFragment();
      const at = flow.screenToFlowPosition(client);
      return [
        { label: 'Add module', run: () => setEditor({ menu: null, addMenu: { client } }) },
        {
          label: 'Paste',
          disabled: !fragment,
          run: done(() => act('graph.paste', { fragment: fragment!, at: { x: Math.round(at.x), y: Math.round(at.y) } })),
        },
        {
          label: 'Tidy up',
          disabled: doc.nodes.length === 0,
          run: done(async () => {
            await act('graph.layout', {});
            requestAnimationFrame(() => void flow.fitView({ ...fitNow(getState().ui.mode === 'expert'), duration: 300 }));
          }),
        },
      ];
    }
  }
}

/** "Connect to…": a searchable list of the ports that fit; choosing one connects (one undo step). */
function ConnectPicker({ target, onClose }: { target: Extract<MenuTarget, { kind: 'port' }>; onClose(): void }) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const expert = useStore((st) => st.ui.mode === 'expert');
  const [query, setQuery] = useState('');
  const [active, setActive] = useState(0);
  const ref = useMemo(() => ({ node: target.node, port: target.port }), [target.node, target.port]);
  const all = useMemo(() => connectCandidates(doc, catalog, ref, target.side, expert), [doc, catalog, ref, target.side, expert]);
  const q = query.trim().toLowerCase();
  const shown = all.filter((c) => !q || c.label.toLowerCase().includes(q));
  const pick = (c: Candidate) => {
    onClose();
    const other = parsePortRef(c.ref)!;
    if (target.side === 'source') completeWire(ref, other, null);
    else completeWire(other, ref, null);
  };
  const onKeyDown = (e: KeyboardEvent) => {
    if (e.key === 'ArrowDown') setActive((i) => Math.min(shown.length - 1, i + 1));
    else if (e.key === 'ArrowUp') setActive((i) => Math.max(0, i - 1));
    else if (e.key === 'Enter' && shown[active]) pick(shown[active]);
    else if (e.key === 'Escape') onClose();
    else return;
    e.preventDefault();
    e.stopPropagation();
  };
  return (
    <div role="dialog" aria-label="Connect to" onKeyDown={onKeyDown}>
      <input
        className={s.addSearch}
        autoFocus
        placeholder={target.side === 'source' ? 'Inputs that fit' : 'Outputs that fit'}
        value={query}
        onChange={(e) => {
          setQuery(e.target.value);
          setActive(0);
        }}
        aria-label="Search ports"
        {...activeOption(PICKER_LIST, shown.length ? active : -1)}
      />
      <ResultList id={PICKER_LIST} label="Ports that fit" active={shown.length ? active : -1}>
        {shown.length === 0 && <li className={s.addEmpty}>No port fits.</li>}
        {shown.map((c, i) => (
          <li
            key={c.ref}
            id={optionId(PICKER_LIST, i)}
            role="option"
            aria-selected={i === active}
            className={s.addItem}
            data-active={i === active}
            onPointerEnter={() => setActive(i)}
            onClick={() => pick(c)}
          >
            <span className={s.addName}>{c.label}</span>
            {c.replaces && <span className={s.addCategory}>replaces {c.replaces}</span>}
          </li>
        ))}
      </ResultList>
    </div>
  );
}

const PICKER_LIST = 'connect-picker-results';
