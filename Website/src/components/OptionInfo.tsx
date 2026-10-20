import { Check, ChevronLeft, ChevronRight, X } from 'lucide-react'
import { useEffect, useRef } from 'react'
import { createPortal } from 'react-dom'
import { useTheme } from '@/lib/theme'
import type { ConfigOption } from '@/lib/types'

/**
 * An option explained in a window: a big picture on top, then what it is. The previous and next buttons (and
 * the arrow keys) move through the step's options without closing it.
 */
export function OptionInfo({
  title,
  options,
  index,
  chosen,
  onGo,
  onChoose,
  onClose,
}: {
  /** The step the options belong to, e.g. "Front slot". */
  title: string
  options: ConfigOption[]
  index: number
  /** The option that is currently chosen in the step. */
  chosen: string | undefined
  onGo: (index: number) => void
  onChoose: (option: string) => void
  onClose: () => void
}) {
  const { resolved } = useTheme()
  const dark = resolved === 'dark'
  const panel = useRef<HTMLDivElement>(null)
  const count = options.length
  const option = options[index]
  const next = () => onGo((index + 1) % count)
  const previous = () => onGo((index - 1 + count) % count)
  const pictureOf = (o: ConfigOption) => (dark && o.imageDark) || o.image

  // Focus moves into the window, and back to where it came from when the window closes.
  useEffect(() => {
    const opener = document.activeElement as HTMLElement | null
    panel.current?.focus()
    return () => opener?.focus()
  }, [])

  // The neighbours' pictures load while this one is read, so switching does not flash.
  useEffect(() => {
    for (const o of [options[(index + 1) % count], options[(index - 1 + count) % count]]) {
      const src = o && pictureOf(o)
      if (src) new Image().src = src
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [index, count, dark])

  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.key === 'Escape') {
        event.preventDefault()
        onClose()
      } else if (event.key === 'ArrowRight') {
        event.preventDefault()
        next()
      } else if (event.key === 'ArrowLeft') {
        event.preventDefault()
        previous()
      } else if (event.key === 'Tab' && panel.current) {
        // Keep Tab inside the window.
        const items = [...panel.current.querySelectorAll<HTMLElement>('button:not(:disabled)')]
        if (items.length === 0) return
        const first = items[0]
        const last = items[items.length - 1]
        if (event.shiftKey && (document.activeElement === first || document.activeElement === panel.current)) {
          event.preventDefault()
          last.focus()
        } else if (!event.shiftKey && document.activeElement === last) {
          event.preventDefault()
          first.focus()
        }
      }
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  })

  if (!option) return null
  const src = pictureOf(option)
  const active = chosen === option.id
  const paragraphs = (option.details ?? option.description ?? '').split(/\n\s*\n/).filter(Boolean)

  // In the page body: the panels above blur their background, which would trap a fixed window inside them.
  return createPortal(
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/70 p-3 backdrop-blur-sm sm:p-6"
      onClick={onClose}
    >
      <div
        ref={panel}
        role="dialog"
        aria-modal="true"
        aria-label={`${option.name}, ${title}`}
        tabIndex={-1}
        onClick={(event) => event.stopPropagation()}
        className="panel flex max-h-full w-full max-w-xl flex-col overflow-y-auto bg-card shadow-2xl outline-none backdrop-blur-none"
      >
        <div className="relative shrink-0 bg-picture">
          {/* One shape for every picture, so the window keeps its size from option to option. */}
          {src ? (
            <img src={src} alt={option.name} className="block aspect-[5/4] w-full object-cover" />
          ) : (
            <div className="aspect-[5/4] w-full" />
          )}
          <button
            type="button"
            onClick={onClose}
            aria-label="Close"
            className="btn-icon absolute top-3 right-3 bg-card/80 backdrop-blur"
          >
            <X className="size-4" />
          </button>
        </div>

        {/* Room for the longest text, so the buttons below do not move from option to option. */}
        <div className="flex flex-col gap-3 p-5 sm:min-h-[14.75rem] sm:p-6">
          <div>
            <p className="text-xs font-medium tracking-wide text-muted-foreground uppercase">
              {title} · {index + 1} of {count}
            </p>
            <h2 className="mt-1 text-xl font-semibold">{option.name}</h2>
          </div>
          <div className="flex flex-col gap-3 text-sm leading-relaxed text-muted-foreground">
            {paragraphs.map((text, i) => (
              <p key={i}>{text}</p>
            ))}
          </div>
        </div>

        <div className="mt-auto flex items-center justify-between gap-2 border-t border-border p-3 sm:px-6">
          <button type="button" className="btn" onClick={previous} disabled={count < 2}>
            <ChevronLeft className="size-4" /> Previous
          </button>
          <button
            type="button"
            className={`btn ${active ? '' : 'btn-primary'}`}
            disabled={active}
            onClick={() => onChoose(option.id)}
          >
            {active ? (
              <>
                <Check className="size-4" /> Chosen
              </>
            ) : (
              'Choose this'
            )}
          </button>
          <button type="button" className="btn" onClick={next} disabled={count < 2}>
            Next <ChevronRight className="size-4" />
          </button>
        </div>
      </div>
    </div>,
    document.body,
  )
}
