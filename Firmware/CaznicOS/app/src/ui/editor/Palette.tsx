/**
 * The palette (PLAN §9.5, §9.6): search, "On the bus" (devices found by the last scan, one click adds them with their
 * address), then the module types by category. Click adds at the centre of the canvas; drag drops where released.
 * Code logic is listed under "Custom blocks"; a code driver under its device category with a "custom" mark (M23).
 */
import { useMemo, useState, type DragEvent } from 'react';
import { RefreshCw } from 'lucide-react';
import s from './editor.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import { useExpert, useOnline } from '../hooks';
import { IconButton, Tooltip } from '../components';
import { CATEGORIES, formatAddr, isCodeBlock, parseAddr, type CatalogIndex } from '../../model/catalog';
import type { ConfigDoc, NodeCategory, NodeTypeDescriptor, ParamValue } from '../../protocol/messages';
import { CategoryGlyph } from './CategoryGlyph';
import { DRAG_TYPE, searchTypes, useAddModule } from './add';

export function Palette() {
  const [query, setQuery] = useState('');
  return (
    <aside className={s.palette} aria-label="Modules">
      <div className={s.paletteSearch}>
        <input type="search" placeholder="Search modules" value={query} onChange={(e) => setQuery(e.target.value)} aria-label="Search modules" />
      </div>
      <div className={s.paletteList}>{query.trim() ? <SearchResults query={query} /> : <Browse />}</div>
    </aside>
  );
}

function SearchResults({ query }: { query: string }) {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const results = useMemo(() => searchTypes(catalog, query, expert), [catalog, query, expert]);
  if (results.length === 0) return <p className={s.paletteNote}>No module matches "{query.trim()}".</p>;
  return (
    <div className={s.paletteSection}>
      {results.map((d) => (
        <PaletteItem key={d.type} descriptor={d} />
      ))}
    </div>
  );
}

function Browse() {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const sections = useMemo(() => paletteSections(catalog, expert), [catalog, expert]);
  return (
    <>
      <OnTheBus />
      {sections.map(({ id, label, types }) => (
        <section key={id} className={s.paletteSection} aria-label={label}>
          <h3 className={`label ${s.paletteHead}`}>{label}</h3>
          {types.map((d) => (
            <PaletteItem key={d.type} descriptor={d} />
          ))}
        </section>
      ))}
    </>
  );
}

/** The palette's categories in order, each with its types; empty categories are left out. */
export function paletteSections(catalog: CatalogIndex, expert: boolean): { id: NodeCategory; label: string; types: NodeTypeDescriptor[] }[] {
  return CATEGORIES.map(({ id, label }) => ({ id, label, types: catalog.inCategory(id, expert) })).filter((section) => section.types.length > 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// On the bus

export interface BusEntry {
  descriptor: NodeTypeDescriptor;
  /** Parameters of the new module: its address, and its multiplexer channel when it sits behind one. */
  params: Record<string, ParamValue>;
  /** Where it was found, for the label: "0x44", or "0x44 · ch 1" behind a multiplexer. */
  where: string;
  /** The same for Simple mode, without hex: "ch 1" behind a multiplexer, "2nd" for a second one of a type, else "". */
  plainWhere: string;
}

/** The descriptor's I2C address parameter. */
const addrParam = (d: NodeTypeDescriptor | undefined): string | undefined => d?.params.find((p) => p.type === 'addr')?.id;
/** Every driver node has the multiplexer channel parameter `mux_ch` (-1 = not behind a multiplexer). */
const MUX_PARAM = 'mux_ch';

/** Key of one place on the bus: a driver type at an address on a multiplexer channel. */
const placeKey = (type: string, addr: number, mux: number) => `${type}@${mux}:${addr}`;

/**
 * Found devices with a matching driver that no module of the working graph uses yet (default addresses count). The
 * device reports matching drivers by id; without matches, every driver that may sit at the address is offered.
 */
export function busEntries(
  found: { addr: string | number; mux_ch?: number | null; matches: string[] }[],
  catalog: CatalogIndex,
  doc: ConfigDoc,
): BusEntry[] {
  const used = new Set<string>();
  for (const node of doc.nodes) {
    const param = addrParam(catalog.get(node.type));
    if (!param) continue;
    const values = catalog.effectiveParams(node);
    used.add(placeKey(node.type, parseAddr(values[param]), Number(values[MUX_PARAM] ?? -1)));
  }
  const entries: BusEntry[] = [];
  for (const device of found) {
    const addr = parseAddr(device.addr);
    const mux = device.mux_ch ?? -1;
    const types = device.matches.length
      ? device.matches.map((id) => catalog.driver(id)).filter((d): d is NodeTypeDescriptor => Boolean(d))
      : catalog.driversForAddress(addr);
    for (const descriptor of types) {
      const param = addrParam(descriptor);
      if (!param || used.has(placeKey(descriptor.type, addr, mux))) continue;
      const behindMux = mux >= 0 && descriptor.params.some((p) => p.id === MUX_PARAM);
      entries.push({
        descriptor,
        params: { [param]: formatAddr(addr), ...(behindMux ? { [MUX_PARAM]: mux } : {}) },
        where: behindMux ? `${formatAddr(addr)} · ch ${mux}` : formatAddr(addr),
        plainWhere: behindMux ? `ch ${mux}` : '',
      });
    }
  }
  return numberTwins(entries);
}

const ORDINAL = ['', '2nd', '3rd', '4th'];

/** Two found devices of one type on the same channel differ only by address: Simple mode numbers them instead. */
function numberTwins(entries: BusEntry[]): BusEntry[] {
  const seen = new Map<string, number>();
  return entries.map((e) => {
    const key = `${e.descriptor.type} ${e.plainWhere}`;
    const n = (seen.get(key) ?? 0) + 1;
    seen.set(key, n);
    if (n === 1) return e;
    const ordinal = ORDINAL[n - 1] ?? `${n}th`;
    return { ...e, plainWhere: e.plainWhere ? `${e.plainWhere} · ${ordinal}` : ordinal };
  });
}

function OnTheBus() {
  const bus = useStore((st) => st.device.bus);
  const catalog = useStore((st) => st.catalog.index);
  const doc = useStore((st) => st.graph.doc);
  const online = useOnline();
  const expert = useExpert();
  const [scanning, setScanning] = useState(false);
  const entries = useMemo(() => (bus ? busEntries(bus.found, catalog, doc) : []), [bus, catalog, doc]);

  // detect: each candidate driver checks the chip's id, so a NeoSlider and an encoder at 0x36 are told apart
  const scan = async () => {
    setScanning(true);
    await act('i2c.scan', { detect: true });
    setScanning(false);
  };

  return (
    <section className={s.paletteSection} aria-label="On the bus">
      <div className={s.paletteHead}>
        <h3 className="label">On the bus</h3>
        <IconButton label={online ? 'Scan the Qwiic bus' : 'Connect a device to scan'} icon={<RefreshCw size={14} strokeWidth={1.5} />} size="s" disabled={!online || scanning} onClick={() => void scan()} />
      </div>
      {entries.map((e) => (
        <PaletteItem key={`${e.descriptor.type}@${e.where}`} descriptor={e.descriptor} found={expert ? e.where : e.plainWhere} params={e.params} />
      ))}
      {entries.length === 0 && <p className={s.paletteNote}>{busNote(bus, scanning)}</p>}
      {bus?.mux && !scanning && <p className={s.paletteNote}>Multiplexer found: modules behind it show their channel (ch 0–3).</p>}
    </section>
  );
}

function busNote(bus: { found: readonly unknown[] } | null, scanning: boolean): string {
  if (scanning) return 'Scanning…';
  if (!bus) return 'Plug in a Qwiic sensor and scan.';
  return bus.found.length ? 'All found devices are in use.' : 'No device answered.';
}

// ---------------------------------------------------------------------------------------------------------------------
// Item

interface PaletteItemProps {
  descriptor: NodeTypeDescriptor;
  /** Set for devices found on the bus: where it was found (may be empty in Simple mode). */
  found?: string;
  params?: Record<string, ParamValue>;
}

function PaletteItem({ descriptor, found, params }: PaletteItemProps) {
  const add = useAddModule();
  const onDragStart = (e: DragEvent) => {
    e.dataTransfer.setData(DRAG_TYPE, JSON.stringify({ type: descriptor.type, params }));
    e.dataTransfer.effectAllowed = 'copy';
  };
  return (
    <Tooltip content={descriptor.summary} side="right">
      <button type="button" className={s.paletteItem} draggable onDragStart={onDragStart} onClick={() => void add(descriptor.type, params ? { params } : {})}>
        <CategoryGlyph category={descriptor.category} />
        <span className={s.paletteName}>{descriptor.name}</span>
        {/* A code driver sits among the devices: the mark tells it runs its own code. */}
        {isCodeBlock(descriptor) && <span className={s.paletteMeta}>custom</span>}
        {found && <span className={s.paletteMeta}>{found}</span>}
        {found !== undefined && <span className={s.paletteAdd}>+</span>}
      </button>
    </Tooltip>
  );
}
