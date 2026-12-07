/**
 * The result list of a search (the add menu, "Connect to…"): the search box keeps the focus while the arrow keys move
 * the active option, which assistive technology follows through `aria-activedescendant`. The list itself is named and
 * in the tab order, so it can be reached and scrolled by keyboard too; it keeps the active option in view.
 */
import { useEffect, useRef, type ReactNode } from 'react';
import s from './editor.module.css';

export const optionId = (list: string, index: number): string => `${list}-${index}`;

/** What the search box (or the list, once focused) says about the active option; -1 for none. */
export function activeOption(list: string, active: number) {
  return { 'aria-controls': list, ...(active >= 0 ? { 'aria-activedescendant': optionId(list, active) } : {}) };
}

export function ResultList({ id, label, active, children }: { id: string; label: string; active: number; children: ReactNode }) {
  const ref = useRef<HTMLUListElement>(null);
  useEffect(() => {
    if (active >= 0) ref.current?.querySelector(`[id="${optionId(id, active)}"]`)?.scrollIntoView({ block: 'nearest' });
  }, [id, active]);
  return (
    <ul ref={ref} id={id} className={s.addResults} role="listbox" aria-label={label} tabIndex={0} {...(active >= 0 ? { 'aria-activedescendant': optionId(id, active) } : {})}>
      {children}
    </ul>
  );
}
