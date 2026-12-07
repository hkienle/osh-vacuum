import { useRef, useState } from 'react';
import { Button, Dialog } from '../components';
import c from '../components/controls.module.css';

interface Props {
  open: boolean;
  title: string;
  confirm: string;
  initial: string;
  maxLength?: number;
  onCancel(): void;
  onConfirm(name: string): void;
}

/** Asks for one name (new or duplicated configuration, renames). */
export function NameDialog({ open, title, confirm, initial, maxLength = 40, onCancel, onConfirm }: Props) {
  const [name, setName] = useState(initial);
  const input = useRef<HTMLInputElement>(null);
  // The suggestion is set while rendering the opening, not in an effect after it: keys typed at once must not be
  // overwritten a moment later.
  const [wasOpen, setWasOpen] = useState(open);
  if (open !== wasOpen) {
    setWasOpen(open);
    if (open) setName(initial);
  }
  const valid = name.trim().length > 0;
  return (
    <Dialog
      open={open}
      onOpenChange={(next) => !next && onCancel()}
      title={title}
      // Focus and select the name as the dialog opens, so typing replaces the suggestion.
      onOpenAutoFocus={(e) => {
        e.preventDefault();
        input.current?.focus();
        input.current?.select();
      }}
      actions={
        <>
          <Button onClick={onCancel}>Cancel</Button>
          <Button variant="primary" disabled={!valid} onClick={() => onConfirm(name.trim())}>
            {confirm}
          </Button>
        </>
      }
    >
      <form onSubmit={(e) => { e.preventDefault(); if (valid) onConfirm(name.trim()); }}>
        <input
          ref={input}
          className={c.input}
          style={{ width: '100%' }}
          aria-label="Name"
          maxLength={maxLength}
          value={name}
          onChange={(e) => setName(e.target.value)}
        />
      </form>
    </Dialog>
  );
}
