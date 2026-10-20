import { X } from 'lucide-react'
import { useEffect, useRef } from 'react'
import { createPortal } from 'react-dom'

/**
 * Asks before a choice in one slot also changes another slot. Confirm applies the choice; cancel leaves things as they are.
 */
export function ConfirmChoice({
  title,
  changes,
  onConfirm,
  onCancel,
}: {
  title: string
  changes: string[]
  onConfirm: () => void
  onCancel: () => void
}) {
  const panel = useRef<HTMLDivElement>(null)

  useEffect(() => {
    const opener = document.activeElement as HTMLElement | null
    panel.current?.focus()
    return () => opener?.focus()
  }, [])

  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key === 'Escape') {
        event.preventDefault()
        event.stopImmediatePropagation()
        onCancel()
      }
    }
    window.addEventListener('keydown', onKey, true)
    return () => window.removeEventListener('keydown', onKey, true)
  }, [onCancel])

  return createPortal(
    <div className="fixed inset-0 z-[60] flex items-center justify-center bg-black/70 p-3 backdrop-blur-sm sm:p-6" onClick={onCancel}>
      <div
        ref={panel}
        role="dialog"
        aria-modal="true"
        aria-label="Confirm this choice"
        tabIndex={-1}
        onClick={(event) => event.stopPropagation()}
        className="panel w-full max-w-md bg-card p-5 shadow-2xl outline-none backdrop-blur-none sm:p-6"
      >
        <div className="flex items-start justify-between gap-3">
          <h2 className="text-xl font-semibold">{title}</h2>
          <button type="button" onClick={onCancel} aria-label="Cancel" className="btn-icon -mr-1 -mt-1">
            <X className="size-4" />
          </button>
        </div>
        <p className="mt-2 text-sm leading-relaxed text-muted-foreground">This also changes choices you already made:</p>
        <ul className="mt-3 flex flex-col gap-2 text-sm leading-relaxed">
          {changes.map((text) => (
            <li key={text} className="rounded-lg bg-muted px-3 py-2">
              {text}
            </li>
          ))}
        </ul>
        <div className="mt-5 flex justify-end gap-2">
          <button type="button" className="btn" onClick={onCancel}>
            Keep my choices
          </button>
          <button type="button" className="btn btn-primary" onClick={onConfirm}>
            Change them
          </button>
        </div>
      </div>
    </div>,
    document.body,
  )
}
