import { ArrowDown, ArrowUp, ListIndentDecrease, ListIndentIncrease, Plus, Trash, TriangleAlert } from 'lucide-react'
import { useEffect, useRef, useState } from 'react'
import { BULLET_KINDS, BulletMarker } from '@/components/BulletMarker'
import { MARK_COLORS } from '@/lib/colors'
import { uid } from '@/lib/id'
import type { Bullet, BulletColor, BulletKind, MarkColor, Step } from '@/lib/types'
import { AutoTextarea } from './AutoTextarea'

interface Props {
  step: Step
  onChange: (bullets: Bullet[], coalesce?: string) => void
  onHighlight: (color: MarkColor | null) => void
}

function MarkerMenu({ bullet, onPick }: { bullet: Bullet; onPick: (kind: BulletKind, color: BulletColor) => void }) {
  const [open, setOpen] = useState(false)
  const ref = useRef<HTMLDivElement>(null)

  useEffect(() => {
    if (!open) return
    const close = (e: PointerEvent) => !ref.current?.contains(e.target as Node) && setOpen(false)
    document.addEventListener('pointerdown', close)
    return () => document.removeEventListener('pointerdown', close)
  }, [open])

  const pick = (kind: BulletKind, color: BulletColor) => {
    onPick(kind, color)
    setOpen(false)
  }

  return (
    <div className="relative" ref={ref}>
      <button
        type="button"
        className="flex size-9 items-center justify-center rounded-lg border border-border bg-background/60 hover:bg-muted"
        onClick={() => setOpen((o) => !o)}
        aria-label="Change bullet color or type"
        aria-expanded={open}
      >
        <BulletMarker bullet={bullet} />
      </button>
      {open && (
        <div className="absolute top-11 left-0 z-30 w-56 rounded-xl border border-border bg-card p-3 shadow-xl">
          <div className="label">Action color</div>
          <div className="mb-3 grid grid-cols-5 gap-1.5">
            {(['neutral', ...MARK_COLORS.map((c) => c.key)] as BulletColor[]).map((c) => (
              <button
                key={c}
                type="button"
                onClick={() => pick('step', c)}
                className={`flex size-8 items-center justify-center rounded-lg hover:bg-muted ${
                  bullet.kind === 'step' && bullet.color === c ? 'bg-muted ring-1 ring-foreground/30' : ''
                }`}
                title={c === 'neutral' ? 'Plain (no mark)' : c}
              >
                <BulletMarker bullet={{ kind: 'step', color: c }} />
              </button>
            ))}
          </div>
          <div className="label">Callout</div>
          <div className="flex flex-col">
            {BULLET_KINDS.filter((k) => k.key !== 'step').map((k) => (
              <button
                key={k.key}
                type="button"
                onClick={() => pick(k.key, bullet.color)}
                className={`flex items-center gap-2.5 rounded-lg px-2 py-1.5 text-sm hover:bg-muted ${
                  bullet.kind === k.key ? 'bg-muted' : ''
                }`}
              >
                <BulletMarker bullet={{ kind: k.key, color: 'neutral' }} size="sm" /> {k.label}
              </button>
            ))}
          </div>
        </div>
      )}
    </div>
  )
}

/** The palette color not yet used by any bullet in this step, so new bullets get a distinct mark. */
export function nextFreeColor(step: Step): MarkColor {
  const used = new Set(step.bullets.map((b) => b.color))
  return MARK_COLORS.find((c) => !used.has(c.key))?.key ?? 'red'
}

export function BulletsEditor({ step, onChange, onHighlight }: Props) {
  const bullets = step.bullets
  const marked = new Set(step.images.flatMap((img) => img.annotations.map((a) => a.color)))

  const set = (id: string, patch: Partial<Bullet>, coalesce?: string) =>
    onChange(
      bullets.map((b) => (b.id === id ? { ...b, ...patch } : b)),
      coalesce,
    )

  const move = (i: number, dir: -1 | 1) => {
    const next = [...bullets]
    const [b] = next.splice(i, 1)
    next.splice(i + dir, 0, b)
    onChange(next)
  }

  const add = () =>
    onChange([...bullets, { id: uid(), kind: 'step', color: nextFreeColor(step), level: 0, text: '' }])

  return (
    <div className="flex flex-col gap-2.5">
      {bullets.length === 0 && (
        <p className="rounded-lg border border-dashed border-border p-4 text-center text-sm text-muted-foreground">
          No instructions yet. Add a bullet for each action — give it the same color as its mark on the image.
        </p>
      )}
      {bullets.map((b, i) => {
        const color = b.kind === 'step' && b.color !== 'neutral' ? b.color : null
        const missingMark = color && !marked.has(color)
        return (
          <div
            key={b.id}
            className={`group flex items-start gap-2 ${b.level === 1 ? 'ml-8' : ''}`}
            onMouseEnter={() => color && onHighlight(color)}
            onMouseLeave={() => onHighlight(null)}
          >
            <MarkerMenu bullet={b} onPick={(kind, c) => set(b.id, { kind, color: c })} />
            <div className="min-w-0 flex-1">
              <AutoTextarea
                value={b.text}
                placeholder={b.kind === 'step' ? 'Describe the action…' : 'Callout text…'}
                onChange={(e) => set(b.id, { text: e.target.value }, `bullet-${b.id}`)}
                onFocus={() => color && onHighlight(color)}
                onBlur={() => onHighlight(null)}
              />
              {missingMark && (
                <p className="mt-1 flex items-center gap-1 text-xs text-amber-600 dark:text-amber-400">
                  <TriangleAlert className="size-3" /> No {color} mark on this step’s images yet
                </p>
              )}
            </div>
            <div className="flex shrink-0 items-center opacity-60 transition group-hover:opacity-100 group-focus-within:opacity-100">
              <button
                type="button"
                className="btn-icon"
                onClick={() => set(b.id, { level: b.level === 1 ? 0 : 1 })}
                title={b.level === 1 ? 'Outdent' : 'Indent'}
              >
                {b.level === 1 ? <ListIndentDecrease className="size-4" /> : <ListIndentIncrease className="size-4" />}
              </button>
              <button type="button" className="btn-icon" disabled={i === 0} onClick={() => move(i, -1)} title="Move up">
                <ArrowUp className="size-4" />
              </button>
              <button
                type="button"
                className="btn-icon"
                disabled={i === bullets.length - 1}
                onClick={() => move(i, 1)}
                title="Move down"
              >
                <ArrowDown className="size-4" />
              </button>
              <button
                type="button"
                className="btn-icon hover:text-red-500"
                onClick={() => onChange(bullets.filter((x) => x.id !== b.id))}
                title="Delete bullet"
              >
                <Trash className="size-4" />
              </button>
            </div>
          </div>
        )
      })}
      <div className="flex flex-wrap items-center justify-between gap-2 pt-1">
        <button type="button" className="btn" onClick={add}>
          <Plus className="size-4" /> Add bullet
        </button>
        <span className="text-xs text-muted-foreground">
          Supports **bold**, *italic*, `code` and [links](https://…)
        </span>
      </div>
    </div>
  )
}
