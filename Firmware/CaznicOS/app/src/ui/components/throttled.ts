/** Rate limiting for values that change fast (a slider drag passing its value on live). */
import { useCallback, useEffect, useRef } from 'react';

/**
 * Passes values on at most every `ms`: the first at once, then the latest one when the time is up. `null` ends it and
 * drops a value still waiting (the drag's end goes out by `onChange`).
 */
export function useThrottled(send: ((value: number) => void) | undefined, ms: number): (value: number | null) => void {
  const sendRef = useRef(send);
  sendRef.current = send;
  const last = useRef(0);
  const waiting = useRef<{ value: number; timer: ReturnType<typeof setTimeout> } | null>(null);
  useEffect(() => () => clearTimeout(waiting.current?.timer), []);
  return useCallback(
    (value: number | null) => {
      if (value === null) {
        clearTimeout(waiting.current?.timer);
        waiting.current = null;
        return;
      }
      if (!sendRef.current) return;
      if (waiting.current) {
        waiting.current.value = value;
        return;
      }
      const due = last.current + ms - Date.now();
      const fire = (v: number) => {
        last.current = Date.now();
        waiting.current = null;
        sendRef.current?.(v);
      };
      if (due <= 0) fire(value);
      else waiting.current = { value, timer: setTimeout(() => waiting.current && fire(waiting.current.value), due) };
    },
    [ms],
  );
}

