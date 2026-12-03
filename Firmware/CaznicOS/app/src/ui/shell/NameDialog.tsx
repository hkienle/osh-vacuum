import { useEffect, useRef, useState } from 'react';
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
  useEffect(() => setName(initial), [initial, open]);
  // Typing replaces the suggested name; the selection waits a frame for the value to arrive.
  useEffect(() => {
    if (!open) return;
    const frame = requestAnimationFrame(() => input.current?.select());
    return () => cancelAnimationFrame(frame);
  }, [open]);
  const valid = name.trim().length > 0;
  return (
    <Dialog
      open={open}
      onOpenChange={(next) => !next && onCancel()}
      title={title}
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
          autoFocus
          aria-label="Name"
          maxLength={maxLength}
          value={name}
          onChange={(e) => setName(e.target.value)}
        />
      </form>
    </Dialog>
  );
}
