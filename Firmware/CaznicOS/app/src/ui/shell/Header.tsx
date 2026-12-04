/**
 * The header (PLAN §9.5): identical on every tab and in both shells. Left to right in order of permanence:
 * product, tabs, configuration group (switcher, PREVIEW, Revert, Apply), device state (battery, AI, link), STOP.
 * On a phone it takes two lines: the tabs and STOP, then the configuration and the device state.
 */
import { useEffect, useRef } from 'react';
import s from './shell.module.css';
import { useStore, type Tab } from '../../state/store';
import { act } from '../../api';
import { LABEL, INFO } from '../strings';
import { Badge, Button, InfoDot, Tooltip } from '../components';
import { applyBlocker, useHasControl, useHasErrors, useOnline, useUnsaved } from '../hooks';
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
      <div className={`${s.group} ${s.deviceGroup}`}>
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
  const list = useRef<HTMLElement>(null);
  // In a narrow window the tab row scrolls; keep the open tab in view (also when an AI switches it).
  useEffect(() => {
    list.current?.querySelector('[aria-selected="true"]')?.scrollIntoView({ block: 'nearest', inline: 'nearest' });
  }, [tab]);
  return (
    <nav ref={list} className={s.tabs} role="tablist" aria-label="Views">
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
  const control = useHasControl();
  const blocker = applyBlocker({ online, control, unsaved, hasErrors, syncing });
  const safeMode = useStore((st) => (st.device.hello?.safe_mode ? (st.device.hello.boot_note ?? INFO.safeMode) : null));

  return (
    <div className={`${s.group} ${s.configGroup}`}>
      <ConfigSwitcher />
      {safeMode && (
        <Tooltip content={safeMode}>
          <span>
            <Badge tone="error" dot>
              Safe mode
            </Badge>
          </span>
        </Tooltip>
      )}
      {(preview || unsaved) && (
        <span className={s.group}>
          <Badge tone="warn" dot>
            <span className={s.badgeText}>{preview ? 'Preview' : 'Unsaved'}</span>
          </Badge>
          <InfoDot text={INFO.preview} side="bottom" />
        </span>
      )}
      <Tooltip content={INFO.revert}>
        <Button mono disabled={!online || !control || !(preview || unsaved)} onClick={() => void act('configs.revert', {})}>
          Revert
        </Button>
      </Tooltip>
      <Tooltip content={blocker ?? INFO.apply}>
        <Button mono variant="primary" disabled={blocker !== null} onClick={() => void act('configs.save', {})}>
          Apply
        </Button>
      </Tooltip>
    </div>
  );
}
