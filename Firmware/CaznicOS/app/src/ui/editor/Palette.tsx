/**
 * The palette (PLAN §9.5, §9.6): search, "On the bus" (devices found by the last scan, one click adds them with their
 * address), then the module types by category. Click adds at the centre of the canvas; drag drops where released.
 */
import { useMemo, useState, type DragEvent } from 'react';
import { RefreshCw } from 'lucide-react';
import s from './editor.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import { useExpert, useOnline } from '../hooks';
import { IconButton, Tooltip } from '../components';
import { CATEGORIES, formatAddr, parseAddr, type CatalogIndex } from '../../model/catalog';
import type { ConfigDoc, NodeTypeDescriptor } from '../../protocol/messages';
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
  return (
    <>
      <OnTheBus />
      {CATEGORIES.map(({ id, label }) => {
        const types = catalog.inCategory(id, expert);
        if (types.length === 0) return null;
        return (
          <section key={id} className={s.paletteSection} aria-label={label}>
            <h3 className={`label ${s.paletteHead}`}>{label}</h3>
            {types.map((d) => (
              <PaletteItem key={d.type} descriptor={d} />
            ))}
          </section>
        );
      })}
    </>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// On the bus

interface BusEntry {
  descriptor: NodeTypeDescriptor;
  /** Parameters of the new module: its address. */
  params: Record<string, string>;
  addr: string;
}

/** The descriptor's I2C address parameter. */
const addrParam = (d: NodeTypeDescriptor | undefined): string | undefined => d?.params.find((p) => p.type === 'addr')?.id;

/** Found devices with a matching driver that no module of the working graph uses yet (default addresses count). */
export function busEntries(found: { addr: string | number; matches: string[] }[], catalog: CatalogIndex, doc: ConfigDoc): BusEntry[] {
  const used = new Set<string>();
  for (const node of doc.nodes) {
    const param = addrParam(catalog.get(node.type));
    if (param) used.add(`${node.type}@${parseAddr(catalog.effectiveParams(node)[param])}`);
  }
  const entries: BusEntry[] = [];
  for (const device of found) {
    const addr = parseAddr(device.addr);
    const types = device.matches.length ? device.matches.map((t) => catalog.get(t)).filter((d): d is NodeTypeDescriptor => Boolean(d)) : catalog.driversForAddress(addr);
    for (const descriptor of types) {
      const param = addrParam(descriptor);
      if (!param || used.has(`${descriptor.type}@${addr}`)) continue;
      entries.push({ descriptor, params: { [param]: formatAddr(addr) }, addr: formatAddr(addr) });
    }
  }
  return entries;
}

function OnTheBus() {
  const bus = useStore((st) => st.device.bus);
  const catalog = useStore((st) => st.catalog.index);
  const doc = useStore((st) => st.graph.doc);
  const online = useOnline();
  const [scanning, setScanning] = useState(false);
  const entries = useMemo(() => (bus ? busEntries(bus.found, catalog, doc) : []), [bus, catalog, doc]);

  const scan = async () => {
    setScanning(true);
    await act('i2c.scan', {});
    setScanning(false);
  };

  return (
    <section className={s.paletteSection} aria-label="On the bus">
      <div className={s.paletteHead}>
        <h3 className="label">On the bus</h3>
        <IconButton label={online ? 'Scan the Qwiic bus' : 'Connect a device to scan'} icon={<RefreshCw size={14} strokeWidth={1.5} />} size="s" disabled={!online || scanning} onClick={() => void scan()} />
      </div>
      {entries.map((e) => (
        <PaletteItem key={`${e.descriptor.type}@${e.addr}`} descriptor={e.descriptor} addr={e.addr} params={e.params} />
      ))}
      {entries.length === 0 && <p className={s.paletteNote}>{busNote(bus, scanning)}</p>}
    </section>
  );
}

function busNote(bus: { found: unknown[] } | null, scanning: boolean): string {
  if (scanning) return 'Scanning…';
  if (!bus) return 'Plug in a Qwiic sensor and scan.';
  return bus.found.length ? 'All found devices are in use.' : 'No device answered.';
}

// ---------------------------------------------------------------------------------------------------------------------
// Item

interface PaletteItemProps {
  descriptor: NodeTypeDescriptor;
  /** Shown for bus devices. */
  addr?: string;
  params?: Record<string, string>;
}

function PaletteItem({ descriptor, addr, params }: PaletteItemProps) {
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
        {addr && <span className={s.paletteMeta}>{addr}</span>}
        {addr && <span className={s.paletteAdd}>+</span>}
      </button>
    </Tooltip>
  );
}
