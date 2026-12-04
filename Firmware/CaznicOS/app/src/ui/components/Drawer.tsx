import type { ReactNode } from 'react';
import { Dialog as RadixDialog } from 'radix-ui';
import s from './overlay.module.css';

interface Props {
  open: boolean;
  onOpenChange(open: boolean): void;
  title: string;
  children: ReactNode;
}

/** Interactions with these do not close the drawer (a dialog's scrim answers the dialog, not the drawer). */
const KEEP_OPEN = '[data-app-header], [role="dialog"], [role="alertdialog"], [data-toaster], [data-dialog-layer]';

/**
 * Side panel from the right edge, below the header (the header stays usable: STOP is always reachable). It lies under
 * the scrim of a dialog opened from it. Its content sits in a plain section, so a header inside it is the panel's own
 * and no second banner (a role="dialog" ancestor does not scope a header; a section does).
 */
export function Drawer({ open, onOpenChange, title, children }: Props) {
  return (
    <RadixDialog.Root open={open} onOpenChange={onOpenChange} modal={false}>
      <RadixDialog.Portal>
        <RadixDialog.Content
          asChild
          onInteractOutside={(e) => {
            // Only the content area closes the drawer. The header (STOP, link chip) stays usable, and confirmations,
            // other dialogs and toasts opened from the drawer are on top of it, not outside it.
            const target = e.target as HTMLElement | null;
            if (target?.closest(KEEP_OPEN)) e.preventDefault();
          }}
        >
          <div className={s.drawer}>
            <RadixDialog.Title className="visually-hidden">{title}</RadixDialog.Title>
            <RadixDialog.Description className="visually-hidden">{title}</RadixDialog.Description>
            <section className={s.drawerContent}>{children}</section>
          </div>
        </RadixDialog.Content>
      </RadixDialog.Portal>
    </RadixDialog.Root>
  );
}
