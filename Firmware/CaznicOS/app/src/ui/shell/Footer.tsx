/** Footer: activity strip (who changed what, incl. AI), Simple/Expert, theme, version. */
import { Popover } from 'radix-ui';
import { Monitor, Moon, Sun } from 'lucide-react';
import s from './shell.module.css';
import o from '../components/overlay.module.css';
import { useStore, type ActivityEntry, type ThemeChoice } from '../../state/store';
import { act } from '../../api';
import { IconButton, Segmented } from '../components';
import { LABEL } from '../strings';
import { formatClock } from '../format';
import { useExpert } from '../hooks';

const THEMES: ThemeChoice[] = ['system', 'light', 'dark'];
const THEME_ICON = { system: Monitor, light: Sun, dark: Moon } as const;

export function Footer({ version }: { version: string }) {
  const mode = useStore((st) => st.ui.mode);
  const theme = useStore((st) => st.ui.theme);
  const ThemeIcon = THEME_ICON[theme];
  const nextTheme = THEMES[(THEMES.indexOf(theme) + 1) % THEMES.length]!;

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
      <IconButton size="s" label={`Theme: ${theme}`} icon={<ThemeIcon size={14} strokeWidth={1.5} />} onClick={() => void act('ui.set_theme', { theme: nextTheme })} />
      <span className={s.version}>v{version}</span>
    </footer>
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
              <Result ok={entry.ok} />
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
      <Result ok={entry.ok} />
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

const Result = ({ ok }: { ok: boolean }) => (
  <span className={`label ${s.result}`} data-ok={ok}>
    {ok ? 'ok' : 'failed'}
  </span>
);

/** Commands are shown with their MCP tool names, the same words an AI uses. */
const toolName = (command: string) => command.replace(/\./g, '_');
