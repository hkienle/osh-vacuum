import { useEffect, useRef, useState, type ReactNode } from 'react';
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
  /** Focus moves here when the dialog opens (Radix's onOpenAutoFocus): call preventDefault to keep it elsewhere. */
  onOpenAutoFocus?(event: Event): void;
}

/** The header's STOP button (shell/StopButton.tsx). */
const STOP = '[data-stop]';
/** Above the scrim; using them neither closes the dialog nor is blocked by it. */
const ABOVE = `${STOP}, [data-toaster]`;

/**
 * Modal dialog. Used only for destructive confirmations, flashing and problem lists (PLAN §9.4).
 *
 * STOP always wins (PLAN R9, MCP.md), also while a dialog waits for an answer that an AI may have raised: the header's
 * STOP stays above the scrim, outside the dialog's inert background, and in the dialog's Tab ring. Radix's modal mode
 * would block it (pointer events off, focus trapped, everything else hidden), so the dialog runs non-modal and does
 * the modal part itself: a scrim, an inert background except STOP and the toasts, Tab cycling through the dialog and
 * STOP, focus back where it was on close.
 */
export function Dialog({ open, onOpenChange, title, description, wide, children, actions, onOpenAutoFocus }: DialogProps) {
  const [layer, setLayer] = useState<HTMLDivElement | null>(null);
  const content = useRef<HTMLDivElement>(null);
  const returnTo = useRef<HTMLElement | null>(null);
  useModalBackground(layer, content);
  return (
    <RadixDialog.Root open={open} onOpenChange={onOpenChange} modal={false}>
      <RadixDialog.Portal>
        <div ref={setLayer} data-dialog-layer>
          <div className={s.scrim} data-scrim />
          <RadixDialog.Content
            ref={content}
            className={cx(s.dialog, wide && s.wide)}
            {...(description ? {} : { 'aria-describedby': undefined })}
            onOpenAutoFocus={(e) => {
              returnTo.current = document.activeElement instanceof HTMLElement ? document.activeElement : null;
              onOpenAutoFocus?.(e);
            }}
            onCloseAutoFocus={(e) => {
              e.preventDefault();
              if (returnTo.current?.isConnected) returnTo.current.focus();
            }}
            onInteractOutside={(e) => {
              // A click on the scrim answers "Cancel"; STOP and the toasts are above it and leave the question open.
              const target = e.target as Element | null;
              if (target?.closest(ABOVE)) e.preventDefault();
            }}
          >
            <RadixDialog.Title className={cx('title', s.dialogTitle)}>{title}</RadixDialog.Title>
            {description && <RadixDialog.Description className={s.dialogBody}>{description}</RadixDialog.Description>}
            {children}
            {actions && <div className={s.dialogActions}>{actions}</div>}
          </RadixDialog.Content>
        </div>
      </RadixDialog.Portal>
    </RadixDialog.Root>
  );
}

/** While `layer` is shown: everything but it, STOP and the toasts is inert, and Tab runs through the dialog and STOP. */
function useModalBackground(layer: HTMLElement | null, content: { current: HTMLElement | null }) {
  useEffect(() => {
    if (!layer) return;
    const keep = [layer, ...document.querySelectorAll<HTMLElement>(ABOVE)];
    const release = inertOthers(keep);
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key !== 'Tab' || e.altKey || e.ctrlKey || e.metaKey || !content.current) return;
      const stop = document.querySelector<HTMLElement>(STOP);
      if (!stop || (stop as HTMLButtonElement).disabled) return;
      const inside = tabbables(content.current);
      const first = inside[0];
      const last = inside[inside.length - 1];
      const at = document.activeElement;
      let next: HTMLElement | undefined;
      if (at === stop) next = e.shiftKey ? last : first;
      else if (!e.shiftKey && at === last) next = stop;
      else if (e.shiftKey && at === first) next = stop;
      if (!next) return;
      e.preventDefault();
      next.focus();
    };
    // Capture: ahead of Radix's own loop, which would keep focus inside the dialog.
    document.addEventListener('keydown', onKeyDown, true);
    return () => {
      document.removeEventListener('keydown', onKeyDown, true);
      release();
    };
  }, [layer, content]);
}

/** Makes every element outside `keep` (and their ancestors) inert, as a modal dialog does; returns the undo. */
function inertOthers(keep: HTMLElement[]): () => void {
  const path = new Set<Element>();
  for (const el of keep) for (let node: Element | null = el; node && node !== document.body; node = node.parentElement) path.add(node);
  const changed: Element[] = [];
  const walk = (parent: Element) => {
    for (const child of Array.from(parent.children)) {
      if (keep.includes(child as HTMLElement)) continue;
      if (path.has(child)) walk(child);
      else if (!child.hasAttribute('inert') && !/^(SCRIPT|STYLE|LINK|TEMPLATE)$/.test(child.tagName)) {
        child.setAttribute('inert', '');
        changed.push(child);
      }
    }
  };
  walk(document.body);
  return () => changed.forEach((el) => el.removeAttribute('inert'));
}

function tabbables(root: HTMLElement): HTMLElement[] {
  return Array.from(root.querySelectorAll<HTMLElement>('a[href], button, input, select, textarea, [tabindex]')).filter(
    (el) => el.tabIndex >= 0 && !(el as HTMLButtonElement).disabled && el.getClientRects().length > 0,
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
