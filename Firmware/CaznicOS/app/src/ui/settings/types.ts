/** The pieces the Settings sections hand to the screen, so one search can run over all of them. */
import type { ReactNode } from 'react';

export type SectionId = 'use' | 'hardware' | 'safety' | 'device' | 'app';

export interface SettingRow {
  key: string;
  /** What the search matches, besides the group title. */
  label: string;
  words?: string;
  element: ReactNode;
}

export interface SettingGroupView {
  key: string;
  title: string;
  rows: SettingRow[];
  /** Shown above the rows, not searched. */
  note?: ReactNode;
}

export interface SectionView {
  id: SectionId;
  title: string;
  /** One line next to the title: how values are stored ("Stored on the device at once"). */
  status?: string;
  /** Above the groups (hidden while searching). */
  lead?: ReactNode;
  groups: SettingGroupView[];
  /** Below the groups (hidden while searching). */
  footer?: ReactNode;
}

/** True if a row matches every word of the query. */
export function rowMatches(row: SettingRow, group: SettingGroupView, query: string): boolean {
  const text = `${row.label} ${row.words ?? ''} ${group.title}`.toLowerCase();
  return query
    .toLowerCase()
    .split(/\s+/)
    .filter(Boolean)
    .every((word) => text.includes(word));
}
