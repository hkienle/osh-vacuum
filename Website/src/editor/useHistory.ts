import { useCallback, useRef, useState } from 'react'

const LIMIT = 200
const COALESCE_MS = 1200

interface HistoryState<T> {
  past: T[]
  present: T
  future: T[]
}

/**
 * Undoable state. Updates sharing a `coalesce` key in quick succession (typing,
 * dragging an annotation) collapse into one undo step.
 */
export function useHistory<T>(initial: T) {
  const [state, setState] = useState<HistoryState<T>>({ past: [], present: initial, future: [] })
  const last = useRef<{ key: string; at: number } | null>(null)

  const set = useCallback((update: (prev: T) => T, coalesce?: string) => {
    const now = Date.now()
    const prev = last.current
    const merge = prev !== null && Boolean(coalesce) && prev.key === coalesce && now - prev.at < COALESCE_MS
    last.current = coalesce ? { key: coalesce, at: now } : null
    setState((s) => {
      const next = update(s.present)
      if (next === s.present) return s
      return {
        past: merge ? s.past : [...s.past, s.present].slice(-LIMIT),
        present: next,
        future: [],
      }
    })
  }, [])

  const reset = useCallback((value: T) => {
    last.current = null
    setState({ past: [], present: value, future: [] })
  }, [])

  const undo = useCallback(() => {
    last.current = null
    setState((s) =>
      s.past.length ? { past: s.past.slice(0, -1), present: s.past[s.past.length - 1], future: [s.present, ...s.future] } : s,
    )
  }, [])

  const redo = useCallback(() => {
    last.current = null
    setState((s) =>
      s.future.length ? { past: [...s.past, s.present], present: s.future[0], future: s.future.slice(1) } : s,
    )
  }, [])

  return {
    value: state.present,
    set,
    reset,
    undo,
    redo,
    canUndo: state.past.length > 0,
    canRedo: state.future.length > 0,
  }
}
