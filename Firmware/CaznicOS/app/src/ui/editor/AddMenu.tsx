/**
 * The searchable add menu (PLAN §9.6): opens at the pointer from `+`, `A`, a double-click on empty canvas, a wire
 * dropped on empty canvas (then filtered to modules that fit, and connected on choice), or "Insert module" on a wire
 * (filtered to modules that can sit in it, and put into it). Arrow keys and Enter pick.
 */
import { useEffect, useMemo, useRef, useState, type KeyboardEvent } from 'react';
import s from './editor.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import { typesCompatible } from '../../model/ports';
import type { PortType } from '../../protocol/messages';
import { useExpert } from '../hooks';
import { CategoryGlyph } from './CategoryGlyph';
import { CATEGORY_LABEL } from './graph-view';
import { searchTypes, useAddModule, type PortFilter } from './add';

const MAX_RESULTS = 12;

export interface AddMenuRequest {
  /** Screen point where the menu opens (and the module lands). */
  client: { x: number; y: number };
  /** Set when a wire was dropped: the new module connects to this port. */
  pending?: { port: string; filter: PortFilter } | undefined;
  /** Set for "Insert module" on a wire: the new module goes into this link. */
  insert?: { from: string; to: string; outType: PortType; inType: PortType } | undefined;
}

export function AddMenu({ request, onClose }: { request: AddMenuRequest; onClose(): void }) {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const add = useAddModule();
  const [query, setQuery] = useState('');
  const [active, setActive] = useState(0);
  const filter = request.pending?.filter ?? null;
  const insert = request.insert;
  const results = useMemo(
    () =>
      searchTypes(catalog, query, expert, filter)
        .filter((d) => !insert || (d.inputs.some((p) => typesCompatible(insert.outType, p.type)) && d.outputs.some((p) => typesCompatible(p.type, insert.inType))))
        .slice(0, MAX_RESULTS),
    [catalog, query, expert, filter, insert],
  );
  const ref = useRef<HTMLDivElement>(null);

  useEffect(() => setActive(0), [query]);
  useEffect(() => {
    const onPointer = (e: PointerEvent) => !ref.current?.contains(e.target as Node) && onClose();
    window.addEventListener('pointerdown', onPointer, true);
    return () => window.removeEventListener('pointerdown', onPointer, true);
  }, [onClose]);

  const pick = (type: string) => {
    onClose();
    if (insert) {
      void act('graph.insert_between', { type, from: insert.from, to: insert.to });
      return;
    }
    const link = request.pending;
    void add(type, {
      client: request.client,
      linkFrom: link?.filter.side === 'source' ? link.port : undefined,
      linkTo: link?.filter.side === 'target' ? link.port : undefined,
    });
  };

  const onKeyDown = (e: KeyboardEvent) => {
    if (e.key === 'Escape') onClose();
    if (e.key === 'ArrowDown') setActive((i) => Math.min(results.length - 1, i + 1));
    if (e.key === 'ArrowUp') setActive((i) => Math.max(0, i - 1));
    if (e.key === 'Enter' && results[active]) pick(results[active].type);
    if (['ArrowDown', 'ArrowUp', 'Enter'].includes(e.key)) e.preventDefault();
  };

  return (
    <div ref={ref} className={s.addMenu} style={menuPosition(request.client)} role="dialog" aria-label="Add a module" onKeyDown={onKeyDown}>
      <input
        className={s.addSearch}
        autoFocus
        placeholder={insert ? 'Modules that fit into this wire' : filter ? 'Modules that fit this port' : 'Search modules'}
        value={query}
        onChange={(e) => setQuery(e.target.value)}
        aria-label="Search modules"
        aria-controls="add-menu-results"
      />
      <ul id="add-menu-results" className={s.addResults} role="listbox">
        {results.length === 0 && <li className={s.addEmpty}>No module matches.</li>}
        {results.map((d, i) => (
          <li
            key={d.type}
            role="option"
            aria-selected={i === active}
            className={s.addItem}
            data-active={i === active}
            onPointerEnter={() => setActive(i)}
            onClick={() => pick(d.type)}
          >
            <CategoryGlyph category={d.category} />
            <span className={s.addName}>{d.name}</span>
            <span className={s.addCategory}>{CATEGORY_LABEL[d.category]}</span>
          </li>
        ))}
      </ul>
    </div>
  );
}

/** Keeps the menu inside the window: it opens down-right of the pointer, or up/left near an edge. */
function menuPosition(client: { x: number; y: number }): { left: number; top: number } {
  const width = 280;
  const height = 360;
  return {
    left: Math.min(client.x, window.innerWidth - width - 8),
    top: Math.min(client.y, window.innerHeight - height - 8),
  };
}
