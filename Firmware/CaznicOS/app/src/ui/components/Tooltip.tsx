import type { ReactElement, ReactNode } from 'react';
import { Tooltip as RadixTooltip } from 'radix-ui';
import s from './overlay.module.css';

interface Props {
  content: ReactNode;
  side?: 'top' | 'right' | 'bottom' | 'left';
  children: ReactElement;
}

/** Hover/focus hint. One provider at the app root sets the delay. */
export function Tooltip({ content, side = 'bottom', children }: Props) {
  if (!content) return children;
  // Disabled buttons fire no pointer events; a wrapper keeps the explanation reachable ("why can't I click this?").
  const disabled = Boolean((children.props as { disabled?: boolean }).disabled);
  const trigger = disabled ? <span className={s.disabledTrigger} tabIndex={0}>{children}</span> : children;
  return (
    <RadixTooltip.Root>
      <RadixTooltip.Trigger asChild>{trigger}</RadixTooltip.Trigger>
      <RadixTooltip.Portal>
        <RadixTooltip.Content className={s.tooltip} side={side} sideOffset={6} collisionPadding={8}>
          {content}
        </RadixTooltip.Content>
      </RadixTooltip.Portal>
    </RadixTooltip.Root>
  );
}

export const TooltipProvider = ({ children }: { children: ReactNode }) => (
  <RadixTooltip.Provider delayDuration={350} skipDelayDuration={200}>
    {children}
  </RadixTooltip.Provider>
);
