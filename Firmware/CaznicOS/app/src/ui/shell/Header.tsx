/**
 * The header (PLAN §9.5): identical on every tab and in both shells. Left to right in order of permanence:
 * product, tabs, configuration group (switcher, PREVIEW, Revert, Apply), device state (battery, AI, link), STOP.
 * When room runs short the configuration and device groups give way first (shorter names, PREVIEW as its dot, Revert
 * and Apply as icons); the tabs only scroll as a last resort. On a phone it takes two lines: the tabs and STOP, then
 * the configuration and the device state.
 */
import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { Check, RotateCcw } from 'lucide-react';
import s from './shell.module.css';
import { useStore, type Tab } from '../../state/store';
import { act } from '../../api';
import { LABEL, INFO } from '../strings';
import { Badge, Button, CaznicLogo, InfoDot, Tooltip } from '../components';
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
        <CaznicLogo className={s.brandLogo} />
        <b>·</b>
        <span className={s.brandSuffix}>CONNECT</span>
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

type Fade = 'start' | 'end' | 'both' | undefined;

/** Which edges of a scrolling row hide more tabs. */
function fadeOf(el: HTMLElement): Fade {
  const start = el.scrollLeft > 1;
  const end = el.scrollLeft + el.clientWidth < el.scrollWidth - 1;
  return start && end ? 'both' : start ? 'start' : end ? 'end' : undefined;
}

/** Scrolls only the tab row (never the page) so the open tab is wholly in view. */
function revealSelected(list: HTMLElement): void {
  const tab = list.querySelector<HTMLElement>('[aria-selected="true"]');
  if (!tab) return;
  const left = tab.offsetLeft - list.offsetLeft;
  if (left < list.scrollLeft) list.scrollLeft = left;
  else if (left + tab.offsetWidth > list.scrollLeft + list.clientWidth) list.scrollLeft = left + tab.offsetWidth - list.clientWidth;
}

function Tabs() {
  const tab = useStore((st) => st.ui.tab);
  const list = useRef<HTMLElement>(null);
  const [fade, setFade] = useState<Fade>();
  // In a window too narrow for every tab the row scrolls: the open tab stays in view (also when an AI switches it or
  // the window changes size), and a fade on the edge that hides more says that there is more.
  useLayoutEffect(() => {
    const el = list.current;
    if (!el) return;
    revealSelected(el);
    setFade(fadeOf(el));
  }, [tab]);
  useEffect(() => {
    const el = list.current;
    if (!el) return;
    const update = () => {
      revealSelected(el);
      setFade(fadeOf(el));
    };
    const observer = new ResizeObserver(update);
    observer.observe(el);
    const onScroll = () => setFade(fadeOf(el));
    el.addEventListener('scroll', onScroll, { passive: true });
    return () => {
      observer.disconnect();
      el.removeEventListener('scroll', onScroll);
    };
  }, []);
  return (
    <nav ref={list} className={s.tabs} role="tablist" aria-label="Views" data-fade={fade}>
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
          <span className={s.badgeWrap}>
            <Badge tone="error" dot>
              <span className={s.badgeText}>Safe mode</span>
            </Badge>
          </span>
        </Tooltip>
      )}
      {(preview || unsaved) && (
        <span className={s.badgeWrap}>
          <Badge tone="warn" dot>
            <span className={s.badgeText}>{preview ? 'Preview' : 'Unsaved'}</span>
          </Badge>
          <InfoDot text={INFO.preview} side="bottom" />
        </span>
      )}
      {/* In a narrower window Revert and Apply are icons; the word stays their accessible name and heads the tooltip. */}
      <Tooltip content={<ActionTip name="Revert" text={INFO.revert} />}>
        <Button mono className={s.configAction} disabled={!online || !control || !(preview || unsaved)} onClick={() => void act('configs.revert', {})}>
          <RotateCcw className={s.actionIcon} size={14} strokeWidth={1.75} aria-hidden />
          <span className={s.actionText}>Revert</span>
        </Button>
      </Tooltip>
      <Tooltip content={<ActionTip name="Apply" text={blocker ?? INFO.apply} />}>
        <Button mono variant="primary" className={s.configAction} disabled={blocker !== null} onClick={() => void act('configs.save', {})}>
          <Check className={s.actionIcon} size={14} strokeWidth={2} aria-hidden />
          <span className={s.actionText}>Apply</span>
        </Button>
      </Tooltip>
    </div>
  );
}

function ActionTip({ name, text }: { name: string; text: string }) {
  return (
    <>
      <strong>{name}</strong>
      {'\n'}
      {text}
    </>
  );
}
