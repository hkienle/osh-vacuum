import type { ReactNode } from 'react';
import { Dialog as RadixDialog } from 'radix-ui';
import s from './overlay.module.css';

interface Props {
  open: boolean;
  onOpenChange(open: boolean): void;
  title: string;
  children: ReactNode;
}

/** Interactions with these do not close the drawer. */
const KEEP_OPEN = '[data-app-header], [role="dialog"], [role="alertdialog"], [data-toaster]';

/** Side panel from the right edge, below the header (the header stays usable: STOP is always reachable). */
export function Drawer({ open, onOpenChange, title, children }: Props) {
  return (
    <RadixDialog.Root open={open} onOpenChange={onOpenChange} modal={false}>
      <RadixDialog.Portal>
        <RadixDialog.Content
          className={s.drawer}
          onInteractOutside={(e) => {
            // Only the content area closes the drawer. The header (STOP, link chip) stays usable, and confirmations,
            // other dialogs and toasts opened from the drawer are on top of it, not outside it.
            const target = e.target as HTMLElement | null;
            if (target?.closest(KEEP_OPEN)) e.preventDefault();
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
