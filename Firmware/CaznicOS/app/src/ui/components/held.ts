/**
 * A number shown locally while a drag is under way. A drag sends one value when it ends, not one per step: each sent
 * value is a request to the device (and a set value is a flash write). After the drag the local value stays until
 * the stored one arrives, so the control does not jump back for the round trip.
 */
import { useEffect, useRef, useState } from 'react';

/** How long the dragged value waits for the stored one before the stored one shows again (a refused value). */
const SETTLE_MS = 2000;

export interface Held {
  /** The dragged value while one is held, else `value`. */
  shown: number | undefined;
  /** The dragged value, or null. */
  held: number | null;
  move(value: number): void;
  /** The drag ended (its value was sent, or nothing changed). */
  end(): void;
}

export function useHeld(value: number | undefined): Held {
  const [held, setHeld] = useState<number | null>(null);
  const dragging = useRef(false);
  const timer = useRef<ReturnType<typeof setTimeout> | undefined>(undefined);
  useEffect(() => {
    if (!dragging.current) setHeld(null);
  }, [value]);
  useEffect(() => () => clearTimeout(timer.current), []);
  return {
    shown: held ?? value,
    held,
    move(next) {
      dragging.current = true;
      clearTimeout(timer.current);
      setHeld(next);
    },
    end() {
      dragging.current = false;
      clearTimeout(timer.current);
      timer.current = setTimeout(() => setHeld(null), SETTLE_MS);
    },
  };
}
