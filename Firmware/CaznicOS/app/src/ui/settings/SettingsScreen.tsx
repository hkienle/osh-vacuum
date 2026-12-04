/**
 * Settings (proposal §5.3, PLAN §9.5): sections by what someone wants to do, a list on the left (chips on a phone)
 * and one search field over every setting. Every row has a label, a control with its unit, an "i" text, Reset when
 * changed, and a line that says where the value applies.
 */
import { Fragment, useState } from 'react';
import { Search } from 'lucide-react';
import s from './settings.module.css';
import { useUseSection } from './UseSection';
import { useHardwareSection } from './HardwareSection';
import { useDeviceSection, useSafetySection } from './DeviceGroups';
import { useAppSection } from './AppSection';
import { rowMatches, type SectionId, type SectionView } from './types';

const NAV: { id: SectionId; label: string }[] = [
  { id: 'use', label: 'Use' },
  { id: 'hardware', label: 'My vacuum' },
  { id: 'safety', label: 'Safety' },
  { id: 'device', label: 'Device' },
  { id: 'app', label: 'App' },
];

export default function SettingsScreen() {
  const sections = [useUseSection(), useHardwareSection(), useSafetySection(), useDeviceSection(), useAppSection()];
  const [current, setCurrent] = useState<SectionId>('use');
  const [query, setQuery] = useState('');
  const searching = query.trim().length > 0;
  const shown = searching ? sections.map((section) => filtered(section, query)).filter((x): x is SectionView => x !== null) : sections.filter((x) => x.id === current);

  return (
    <div className={s.screen}>
      <nav className={s.nav} aria-label="Settings sections">
        <label className={s.search}>
          <Search size={14} strokeWidth={1.5} aria-hidden />
          <input type="search" value={query} placeholder="Search settings" onChange={(e) => setQuery(e.target.value)} aria-label="Search settings" />
        </label>
        <ul className={s.sections}>
          {NAV.map((item) => (
            <li key={item.id}>
              <button
                type="button"
                className={s.sectionButton}
                aria-current={!searching && current === item.id ? 'page' : undefined}
                onClick={() => {
                  setQuery('');
                  setCurrent(item.id);
                }}
              >
                {item.label}
              </button>
            </li>
          ))}
        </ul>
      </nav>
      <div className={s.column}>
        {shown.map((section) => (
          <Section key={section.id} section={section} searching={searching} />
        ))}
        {searching && shown.length === 0 && <p className={s.note}>No setting matches “{query.trim()}”.</p>}
      </div>
    </div>
  );
}

/** A section with only the rows that match, or null when none does. */
function filtered(section: SectionView, query: string): SectionView | null {
  const groups = section.groups
    .map((group) => ({ ...group, rows: group.rows.filter((row) => rowMatches(row, group, query)) }))
    .filter((group) => group.rows.length > 0);
  return groups.length ? { ...section, groups } : null;
}

function Section({ section, searching }: { section: SectionView; searching: boolean }) {
  return (
    <section className={s.section} aria-label={section.title}>
      <div className={s.head}>
        <h2 className={`label ${s.title}`}>{section.title}</h2>
        {section.status && <span className={s.status}>{section.status}</span>}
      </div>
      {!searching && section.lead}
      {section.groups.map((group) => (
        <section key={group.key} className={s.group} aria-label={group.title}>
          <h3 className={`label ${s.groupTitle}`}>{group.title}</h3>
          <div className={s.fields}>
            {group.note}
            {group.rows.map((row) => (
              <Fragment key={row.key}>{row.element}</Fragment>
            ))}
          </div>
        </section>
      ))}
      {!searching && section.footer}
    </section>
  );
}
