import type { ReactNode } from 'react';
import { Dialog as RadixDialog } from 'radix-ui';
import s from './overlay.module.css';

interface Props {
  open: boolean;
  onOpenChange(open: boolean): void;
  title: string;
  children: ReactNode;
}

/** Side panel from the right edge, below the header (the header stays usable: STOP is always reachable). */
export function Drawer({ open, onOpenChange, title, children }: Props) {
  return (
    <RadixDialog.Root open={open} onOpenChange={onOpenChange} modal={false}>
      <RadixDialog.Portal>
        <RadixDialog.Content
          className={s.drawer}
          onInteractOutside={(e) => {
            // Clicks in the header (STOP, link chip) must not be swallowed; only the content area closes the drawer.
            const target = e.target as HTMLElement;
            if (target.closest('[data-app-header]')) e.preventDefault();
          }}
        >
          <RadixDialog.Title className="visually-hidden">{title}</RadixDialog.Title>
          <RadixDialog.Description className="visually-hidden">{title}</RadixDialog.Description>
          {children}
        </RadixDialog.Content>
      </RadixDialog.Portal>
    </RadixDialog.Root>
  );
}
