/**
 * `peak` (Dashboard peak block): the highest (or lowest) value since the last reset, large; the current value small
 * below it; and a Reset button that presses the block's Reset button input for a moment, like the Dashboard button
 * block. The device keeps the peak; the card only shows it.
 */
import { useState } from 'react';
import { ArrowDownToLine, ArrowUpToLine, RotateCcw } from 'lucide-react';
import s from './blocks.module.css';
import { act } from '../../../api';
import { Button } from '../../components';
import { formatNumber } from '../../format';
import { useHasControl, useOnline } from '../../hooks';
import { useNumber } from './shared';
import { useInputFormat, useNodeParams } from './wired';
import { HeroNumber } from './bigvalue';
import type { CompositeProps } from './registry';

/** How long Reset holds the press input: long enough that the device sees it in a tick. */
export const RESET_HOLD_MS = 150;

export function PeakWidget({ card }: CompositeProps) {
  const format = useInputFormat(card.node, 'value');
  const params = useNodeParams(card.node);
  const lowest = params.mode === 'min';
  const peak = useNumber(`${card.node}.peak`);
  const now = useNumber(`${card.node}.value`);
  const Icon = lowest ? ArrowDownToLine : ArrowUpToLine;
  return (
    <div className={s.peak}>
      <span className={`label ${s.peakCaption}`}>
        <Icon size={12} strokeWidth={1.75} aria-hidden />
        {lowest ? 'Lowest' : 'Highest'}
      </span>
      <HeroNumber text={peak === null ? null : formatNumber(peak, format.decimals)} unit={format.unit} max={52} />
      <div className={s.peakFoot}>
        <span className={s.peakNow} data-invalid={now === null}>
          now {now === null ? '--' : formatNumber(now, format.decimals)}
          {now !== null && format.unit ? ` ${format.unit}` : ''}
        </span>
        <ResetButton node={card.node} />
      </div>
    </div>
  );
}

/** Presses the block's `press` input: down, then up once the press was sent and at least RESET_HOLD_MS passed. */
function ResetButton({ node }: { node: string }) {
  const online = useOnline();
  const control = useHasControl();
  const [pressing, setPressing] = useState(false);
  const enabled = online && control;

  const reset = () => {
    if (!enabled || pressing) return;
    setPressing(true);
    const down = act('live.control_down', { node });
    const held = new Promise((resolve) => setTimeout(resolve, RESET_HOLD_MS));
    // Always let go, also when the press failed: a held Reset would keep the peak at the current value.
    void Promise.allSettled([down, held])
      .then(() => act('live.control_up', { node }))
      .catch(() => undefined)
      .finally(() => setPressing(false));
  };

  return (
    <Button
      size="s"
      className={s.peakReset}
      data-lit={pressing}
      disabled={!enabled}
      title={!online ? 'Connect a device to reset it' : !control ? 'Another app has control of the device' : 'Start again from the current value'}
      onClick={reset}
    >
      <RotateCcw size={12} strokeWidth={1.75} aria-hidden />
      Reset
    </Button>
  );
}
