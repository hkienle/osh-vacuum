import { afterEach, describe, expect, it, vi } from 'vitest';
import { renderHook } from '@testing-library/react';
import { useThrottled } from './throttled';

afterEach(() => vi.useRealTimers());

describe('useThrottled', () => {
  it('passes the first value at once and then the latest one per interval', () => {
    vi.useFakeTimers();
    const sent: number[] = [];
    const { result } = renderHook(() => useThrottled((v) => sent.push(v), 66));
    result.current(1);
    expect(sent).toEqual([1]);
    for (const v of [2, 3, 4]) result.current(v);
    expect(sent).toEqual([1]);
    vi.advanceTimersByTime(70);
    expect(sent).toEqual([1, 4]);
    vi.advanceTimersByTime(100);
    result.current(5);  // the interval is over: at once again
    expect(sent).toEqual([1, 4, 5]);
  });

  it('drops a waiting value when the drag ends, and after unmount', () => {
    vi.useFakeTimers();
    const sent: number[] = [];
    const { result, unmount } = renderHook(() => useThrottled((v) => sent.push(v), 66));
    result.current(1);
    result.current(2);
    result.current(null);
    vi.advanceTimersByTime(100);
    expect(sent).toEqual([1]);
    vi.advanceTimersByTime(100);
    result.current(3);
    result.current(4);
    unmount();
    vi.advanceTimersByTime(100);
    expect(sent).toEqual([1, 3]);
  });
});
