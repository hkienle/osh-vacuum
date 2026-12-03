/** The device log (Expert, PLAN §9.5): newest at the bottom, filter by level, follow new lines, copy for a bug report. */
import { useEffect, useRef, useState } from 'react';
import { ClipboardCopy } from 'lucide-react';
import s from './device.module.css';
import { useStore, type LogEntry } from '../../state/store';
import { Button, EmptyState, Segmented, Toggle, type SegmentedOption } from '../components';
import { formatClock } from '../format';
import { copyText } from '../copy';

type Filter = 'all' | 'warn' | 'error';

const FILTERS: SegmentedOption<Filter>[] = [
  { value: 'all', label: 'All' },
  { value: 'warn', label: 'Warnings' },
  { value: 'error', label: 'Errors' },
];

const RANK: Record<string, number> = { error: 2, warn: 1, warning: 1 };

function passes(entry: LogEntry, filter: Filter): boolean {
  const rank = RANK[entry.level] ?? 0;
  return filter === 'all' || (filter === 'warn' ? rank >= 1 : rank >= 2);
}

const asText = (e: LogEntry) => `${formatClock(e.at)} ${e.level.toUpperCase().padEnd(5)} ${e.msg}`;

export function LogTab() {
  const log = useStore((st) => st.device.log);
  const [filter, setFilter] = useState<Filter>('all');
  const [follow, setFollow] = useState(true);
  const end = useRef<HTMLDivElement>(null);
  const shown = log.filter((e) => passes(e, filter));

  useEffect(() => {
    if (follow) end.current?.scrollIntoView({ block: 'end' });
  }, [follow, shown.length]);

  return (
    <>
      <div className={s.logBar}>
        <Segmented value={filter} options={FILTERS} onChange={(f) => setFilter(f)} size="s" aria-label="Level" />
        <div className={s.actions}>
          <label className={s.inlineToggle}>
            <Toggle on={follow} onChange={setFollow} aria-label="Follow new lines" />
            <span className="label">Follow</span>
          </label>
          <Button size="s" variant="quiet" disabled={shown.length === 0} onClick={() => void copyText(shown.map(asText).join('\n'), 'Log')}>
            <ClipboardCopy size={14} strokeWidth={1.5} /> Copy
          </Button>
        </div>
      </div>
      {shown.length === 0 ? (
        <div className={s.section}>
          <EmptyState text={log.length === 0 ? 'No log lines yet.' : 'No lines at this level.'} />
        </div>
      ) : (
        <ol className={s.log}>
          {shown.map((e, i) => (
            <li key={`${e.at}-${i}`} className={s.logLine} data-level={e.level}>
              <span className={s.logTime}>{formatClock(e.at)}</span>
              <span className={s.logLevel}>{e.level}</span>
              <span className={s.logMsg}>{e.msg}</span>
            </li>
          ))}
        </ol>
      )}
      <div ref={end} />
    </>
  );
}
