/** Footer: activity strip (who changed what, incl. AI), Simple/Expert, appearance (design and theme), version. */
import { Popover } from 'radix-ui';
import { Palette } from 'lucide-react';
import s from './shell.module.css';
import o from '../components/overlay.module.css';
import { useStore, type ActivityEntry } from '../../state/store';
import { act } from '../../api';
import { IconButton, Segmented } from '../components';
import { LABEL } from '../strings';
import { formatClock } from '../format';
import { useExpert } from '../hooks';

export function Footer({ version }: { version: string }) {
  const mode = useStore((st) => st.ui.mode);

  return (
    <footer className={s.footer}>
      <ActivityStrip />
      <Segmented
        size="s"
        aria-label="Detail level"
        value={mode}
        options={[{ value: 'simple', label: 'Simple' }, { value: 'expert', label: 'Expert' }]}
        onChange={(next) => void act('ui.set_mode', { mode: next })}
      />
      <Appearance />
      <span className={s.version}>v{version}</span>
    </footer>
  );
}

/** Design (Classic / Modern) and theme (follow the system, light, dark), both stored for the next start. */
function Appearance() {
  const design = useStore((st) => st.ui.design);
  const theme = useStore((st) => st.ui.theme);
  return (
    <Popover.Root>
      <Popover.Trigger asChild>
        <IconButton size="s" label="Appearance" icon={<Palette size={14} strokeWidth={1.5} />} />
      </Popover.Trigger>
      <Popover.Portal>
        <Popover.Content className={`${o.popover} ${s.appearance}`} side="top" align="end" sideOffset={8} aria-label="Appearance">
          <span className="label">Design</span>
          <Segmented
            size="s"
            aria-label="Design"
            value={design}
            options={[{ value: 'classic', label: 'Classic' }, { value: 'modern', label: 'Modern' }]}
            onChange={(next) => void act('ui.set_design', { design: next })}
          />
          <span className="label">Theme</span>
          <Segmented
            size="s"
            aria-label="Theme"
            value={theme}
            options={[{ value: 'system', label: 'System' }, { value: 'light', label: 'Light' }, { value: 'dark', label: 'Dark' }]}
            onChange={(next) => void act('ui.set_theme', { theme: next })}
          />
        </Popover.Content>
      </Popover.Portal>
    </Popover.Root>
  );
}

function ActivityStrip() {
  const activity = useStore((st) => st.activity);
  const expert = useExpert();
  const last = activity[activity.length - 1];
  return (
    <Popover.Root>
      <Popover.Trigger asChild>
        <button className={s.activity} disabled={!last}>
          <span className="label">Activity</span>
          {last ? <ActivityLine entry={last} expert={expert} /> : <span className="muted">–</span>}
        </button>
      </Popover.Trigger>
      <Popover.Portal>
        <Popover.Content className={`${o.popover} ${s.activityPanel}`} side="top" align="start" sideOffset={8}>
          {[...activity].reverse().slice(0, 100).map((entry) => (
            <div key={entry.seq} className={s.activityRow}>
              <span className={s.time}>{formatClock(entry.at)}</span>
              <Source source={entry.source} />
              <span className={s.command} data-plain={!expert}>{commandText(entry, expert)}</span>
              <span className={s.summary} title={entry.error?.hint ?? summaryText(entry, expert)}>
                {summaryText(entry, expert)}
              </span>
              <Result entry={entry} />
            </div>
          ))}
        </Popover.Content>
      </Popover.Portal>
    </Popover.Root>
  );
}

function ActivityLine({ entry, expert }: { entry: ActivityEntry; expert: boolean }) {
  return (
    <span className={s.activityLine}>
      <Source source={entry.source} />
      <span className={s.command} data-plain={!expert}>{commandText(entry, expert)}</span>
      <span className={s.summary}>{summaryText(entry, expert)}</span>
      <Result entry={entry} />
    </span>
  );
}

/** Expert: the MCP tool name an AI would call. Simple: the command's title. */
const commandText = (entry: ActivityEntry, expert: boolean) => (expert ? toolName(entry.command) : entry.title);
/** Expert: the summary with ids. Simple: plain words with module and parameter names. */
const summaryText = (entry: ActivityEntry, expert: boolean) => (expert ? entry.summary : entry.plain);

const Source = ({ source }: { source: ActivityEntry['source'] }) => (
  <span className={s.source} data-source={source}>
    {LABEL.sources[source]}
  </span>
);

/** ok, failed, or cancelled (the person said no), which is neither and keeps the neutral label colour. */
const Result = ({ entry }: { entry: ActivityEntry }) => (
  <span className={`label ${s.result}`} data-ok={entry.cancelled ? undefined : entry.ok}>
    {entry.cancelled ? 'cancelled' : entry.ok ? 'ok' : 'failed'}
  </span>
);

/** Commands are shown with their MCP tool names, the same words an AI uses. */
const toolName = (command: string) => command.replace(/\./g, '_');
