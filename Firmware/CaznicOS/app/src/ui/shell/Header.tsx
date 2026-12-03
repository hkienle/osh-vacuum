/**
 * The header (PLAN §9.5): identical on every tab and in both shells. Left to right in order of permanence:
 * product, tabs, configuration group (switcher, PREVIEW, Revert, Apply), device state (battery, AI, link), STOP.
 */
import s from './shell.module.css';
import { useStore, type Tab } from '../../state/store';
import { act } from '../../api';
import { LABEL, INFO } from '../strings';
import { Badge, Button, InfoDot, Tooltip } from '../components';
import { useHasErrors, useOnline, useUnsaved } from '../hooks';
import { ConfigSwitcher } from './ConfigSwitcher';
import { BatteryChip } from './BatteryChip';
import { LinkChip, AiChip } from './LinkChip';
import { StopButton } from './StopButton';

const TABS: Tab[] = ['dashboard', 'configuration', 'settings'];

export function Header() {
  return (
    <header className={s.header} data-app-header>
      <span className={s.brand}>
        CAZNIC<b>·</b>OS
      </span>
      <Tabs />
      <span className={s.spacer} />
      <ConfigGroup />
      <span className={s.divider} />
      <div className={s.group}>
        <BatteryChip />
        <AiChip />
        <LinkChip />
      </div>
      <StopButton />
    </header>
  );
}

function Tabs() {
  const tab = useStore((st) => st.ui.tab);
  return (
    <nav className={s.tabs} role="tablist" aria-label="Views">
      {TABS.map((id) => (
        <button key={id} role="tab" aria-selected={tab === id} className={s.tab} onClick={() => void act('ui.navigate', { tab: id })}>
          {LABEL.tabs[id]}
        </button>
      ))}
    </nav>
  );
}

function ConfigGroup() {
  const online = useOnline();
  const unsaved = useUnsaved();
  const hasErrors = useHasErrors();
  const preview = useStore((st) => st.graph.preview);
  const syncing = useStore((st) => st.graph.syncing);
  const canApply = online && unsaved && !hasErrors && !syncing;
  const applyHint = !unsaved ? 'Everything is stored' : hasErrors ? 'Fix the problems first' : INFO.apply;

  return (
    <div className={s.group}>
      <ConfigSwitcher />
      {(preview || unsaved) && (
        <span className={s.group}>
          <Badge tone="warn" dot>
            {preview ? 'Preview' : 'Unsaved'}
          </Badge>
          <InfoDot text={INFO.preview} side="bottom" />
        </span>
      )}
      <Tooltip content={INFO.revert}>
        <Button mono disabled={!online || !(preview || unsaved)} onClick={() => void act('configs.revert', {})}>
          Revert
        </Button>
      </Tooltip>
      <Tooltip content={applyHint}>
        <Button mono variant="primary" disabled={!canApply} onClick={() => void act('configs.save', {})}>
          Apply
        </Button>
      </Tooltip>
    </div>
  );
}
