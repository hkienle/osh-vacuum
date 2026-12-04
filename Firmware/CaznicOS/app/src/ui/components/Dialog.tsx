import type { ReactNode } from 'react';
import { Dialog as RadixDialog } from 'radix-ui';
import s from './overlay.module.css';
import { cx } from '../cx';
import { Button } from './Button';
import { Badge } from './display';
import { useConfirm } from '../../state/confirm';

interface DialogProps {
  open: boolean;
  onOpenChange(open: boolean): void;
  title: string;
  /** Short description under the title. */
  description?: ReactNode;
  wide?: boolean;
  children?: ReactNode;
  actions?: ReactNode;
}

/** Modal dialog. Used only for destructive confirmations, flashing and problem lists (PLAN §9.4). */
export function Dialog({ open, onOpenChange, title, description, wide, children, actions }: DialogProps) {
  return (
    <RadixDialog.Root open={open} onOpenChange={onOpenChange}>
      <RadixDialog.Portal>
        <RadixDialog.Overlay className={s.scrim} />
        <RadixDialog.Content className={cx(s.dialog, wide && s.wide)} {...(description ? {} : { 'aria-describedby': undefined })}>
          <RadixDialog.Title className={cx('title', s.dialogTitle)}>{title}</RadixDialog.Title>
          {description && <RadixDialog.Description className={s.dialogBody}>{description}</RadixDialog.Description>}
          {children}
          {actions && <div className={s.dialogActions}>{actions}</div>}
        </RadixDialog.Content>
      </RadixDialog.Portal>
    </RadixDialog.Root>
  );
}

/** Answers `askUser()` requests (state/confirm.ts). Mounted once in the app frame. */
export function ConfirmHost() {
  const pending = useConfirm((state) => state.pending);
  if (!pending) return null;
  return (
    <Dialog
      open
      onOpenChange={(open) => !open && pending.resolve(false)}
      title={pending.title}
      description={pending.body}
      actions={
        <>
          <Button onClick={() => pending.resolve(false)}>Cancel</Button>
          <Button variant={pending.danger ? 'danger' : 'primary'} onClick={() => pending.resolve(true)} autoFocus>
            {pending.confirm}
          </Button>
        </>
      }
    >
      {pending.requestedBy === 'ai' && <Badge tone="accent" className={s.requestedBy}>Requested by AI</Badge>}
    </Dialog>
  );
}
