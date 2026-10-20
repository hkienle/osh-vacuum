import { ChevronLeft, ChevronRight, ImageOff, Link2, Maximize2, Package, Wrench, X } from 'lucide-react'
import { useEffect, useRef, useState } from 'react'
import type { Component, MarkColor, Step } from '@/lib/types'
import { AnnotatedImage, frameAspect } from './AnnotatedImage'
import { BulletMarker } from './BulletMarker'
import { RichText } from './RichText'

interface StepViewProps {
  step: Step
  index: number
  components: Component[]
}

/** "Step 3 · Title" with a link to the step, as at the top of every step. */
export function StepHeading({ index, title }: { index: number; title: string }) {
  const anchor = `step-${index + 1}`
  return (
    <div className="mb-4 flex items-baseline gap-3">
      <h2 className="text-xl font-semibold tracking-tight sm:text-2xl">
        <span className="mr-3 text-muted-foreground">Step {index + 1}</span>
        {title}
      </h2>
      <a
        href={`#${anchor}`}
        className="text-muted-foreground/60 transition hover:text-foreground"
        aria-label={`Link to step ${index + 1}`}
      >
        <Link2 className="size-4" />
      </a>
    </div>
  )
}

export function StepView({ step, index, components }: StepViewProps) {
  const [active, setActive] = useState(0)
  const [highlight, setHighlight] = useState<MarkColor | null>(null)
  const [zoomed, setZoomed] = useState(false)
  const image = step.images[Math.min(active, step.images.length - 1)]
  const aspect = frameAspect(step.images)
  const anchor = `step-${index + 1}`

  const byId = new Map(components.map((c) => [c.id, c]))
  const parts = step.parts
    .map((p) => ({ ...p, component: byId.get(p.componentId) }))
    .filter((p): p is typeof p & { component: Component } => Boolean(p.component))

  function focusColor(color: MarkColor) {
    if (image?.annotations.some((a) => a.color === color)) return
    const idx = step.images.findIndex((img) => img.annotations.some((a) => a.color === color))
    if (idx >= 0) setActive(idx)
  }

  return (
    <section id={anchor} className="scroll-mt-8">
      <StepHeading index={index} title={step.title || 'Untitled step'} />

      <div className="grid gap-6 lg:grid-cols-[minmax(0,7fr)_minmax(0,5fr)]">
        <div className="panel group relative -mx-6 overflow-hidden rounded-none border-x-0 sm:mx-0 sm:rounded-2xl sm:border-x">
          {image ? (
            <>
              <button
                type="button"
                className="block w-full bg-picture"
                onClick={() => setZoomed(true)}
                aria-label="Enlarge image"
              >
                <AnnotatedImage image={image} highlight={highlight} aspect={aspect} aria-label={step.title} />
              </button>
              <span className="pointer-events-none absolute top-3 right-3 rounded-full bg-black/50 p-1.5 text-white opacity-0 transition group-hover:opacity-100 [@media(hover:none)]:opacity-70">
                <Maximize2 className="size-4" />
              </span>
            </>
          ) : (
            <div
              className="flex w-full items-center justify-center text-muted-foreground"
              style={{ aspectRatio: aspect }}
            >
              <ImageOff className="size-8 opacity-50" />
            </div>
          )}
        </div>

        <div className="flex min-w-0 flex-col gap-5">
          {step.images.length > 1 && (
            <div className="flex flex-wrap gap-2">
              {step.images.map((img, i) => (
                <button
                  key={img.id}
                  type="button"
                  onClick={() => setActive(i)}
                  className={`w-24 overflow-hidden rounded-lg border-2 bg-picture transition ${
                    i === active ? 'border-neon' : 'border-transparent opacity-70 hover:opacity-100'
                  }`}
                  aria-label={`Show image ${i + 1}`}
                  aria-pressed={i === active}
                >
                  <AnnotatedImage image={img} aspect={aspect} />
                </button>
              ))}
            </div>
          )}

          {parts.length > 0 && (
            <div className="flex flex-wrap gap-2">
              {parts.map(({ component, quantity }) => (
                <span
                  key={component.id}
                  className="inline-flex items-center gap-1.5 rounded-full border border-border bg-muted/60 px-2.5 py-1 text-xs text-foreground/80"
                >
                  {component.kind === 'tool' ? <Wrench className="size-3.5" /> : <Package className="size-3.5" />}
                  {component.name}
                  {component.kind === 'part' && <span className="text-muted-foreground">×{quantity}</span>}
                </span>
              ))}
            </div>
          )}

          <ul className="flex flex-col gap-3.5">
            {step.bullets.map((b) => {
              const color = b.kind === 'step' && b.color !== 'neutral' ? b.color : null
              return (
                <li
                  key={b.id}
                  className={`flex gap-3 rounded-lg text-[15px] leading-relaxed text-foreground/85 transition ${
                    b.level === 1 ? 'ml-7' : ''
                  } ${color ? 'cursor-default' : ''} ${b.kind === 'warning' ? 'text-foreground' : ''}`}
                  onPointerEnter={(e) => color && e.pointerType === 'mouse' && setHighlight(color)}
                  onPointerLeave={(e) => color && e.pointerType === 'mouse' && setHighlight(null)}
                  onPointerUp={(e) => {
                    if (!color) return
                    focusColor(color)
                    // Touch has no hover, so a tap toggles the highlight instead.
                    if (e.pointerType !== 'mouse') setHighlight((h) => (h === color ? null : color))
                  }}
                >
                  <span className="mt-[0.3rem] flex size-[18px] shrink-0 items-center justify-center">
                    <BulletMarker bullet={b} />
                  </span>
                  <span className="min-w-0">
                    <RichText text={b.text} />
                  </span>
                </li>
              )
            })}
          </ul>
        </div>
      </div>

      {zoomed && image && (
        <Lightbox
          aspect={(image.width || 4) / (image.height || 3)}
          caption={`Step ${index + 1} · ${step.title}`}
          position={step.images.length > 1 ? { index: active, count: step.images.length } : undefined}
          onNavigate={(delta) => setActive((i) => (i + delta + step.images.length) % step.images.length)}
          onClose={() => setZoomed(false)}
        >
          <AnnotatedImage image={image} highlight={highlight} aria-label={step.title} />
        </Lightbox>
      )}
    </section>
  )
}

interface LightboxProps {
  children: React.ReactNode
  /** Image width / height, used to fit the image into the viewport. */
  aspect: number
  caption: string
  position?: { index: number; count: number }
  onNavigate: (delta: number) => void
  onClose: () => void
}

function Lightbox({ children, aspect, caption, position, onNavigate, onClose }: LightboxProps) {
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'Escape') onClose()
      else if (position && e.key === 'ArrowLeft') onNavigate(-1)
      else if (position && e.key === 'ArrowRight') onNavigate(1)
    }
    window.addEventListener('keydown', onKey)
    document.body.style.overflow = 'hidden'
    return () => {
      window.removeEventListener('keydown', onKey)
      document.body.style.overflow = ''
    }
  }, [onClose, onNavigate, position])

  const navButton = 'absolute top-1/2 -translate-y-1/2 rounded-full bg-black/50 p-2.5 text-white transition hover:bg-black/70'

  return (
    <div
      className="fixed inset-0 z-50 flex flex-col items-center justify-center gap-2 bg-black/90 p-2 backdrop-blur-sm sm:p-4"
      role="dialog"
      aria-modal="true"
      aria-label={caption}
      onClick={onClose}
    >
      <div
        className="relative overflow-hidden rounded-lg bg-picture"
        // Largest size that fits the viewport (minus the caption line) at the image's aspect ratio.
        style={{ width: `min(100%, calc((100dvh - 4rem) * ${aspect}))` }}
        onClick={(e) => e.stopPropagation()}
      >
        <ZoomPane key={position?.index} onSwipe={position ? onNavigate : undefined}>
          {children}
        </ZoomPane>
        {position && (
          <>
            <button type="button" className={`${navButton} left-3`} onClick={() => onNavigate(-1)} aria-label="Previous image">
              <ChevronLeft className="size-5" />
            </button>
            <button type="button" className={`${navButton} right-3`} onClick={() => onNavigate(1)} aria-label="Next image">
              <ChevronRight className="size-5" />
            </button>
          </>
        )}
        <button
          type="button"
          className="absolute top-3 right-3 rounded-full bg-black/50 p-2 text-white transition hover:bg-black/70"
          onClick={onClose}
          aria-label="Close"
        >
          <X className="size-5" />
        </button>
      </div>
      <p className="max-w-full truncate px-2 text-sm text-white/75">
        {caption}
        {position && <span className="ml-3 text-white/50">{position.index + 1} / {position.count}</span>}
      </p>
      <p className="hidden text-xs text-white/50 [@media(hover:none)_and_(orientation:portrait)]:block">
        Pinch or double-tap to zoom
      </p>
    </div>
  )
}

const MAX_ZOOM = 5
const DOUBLE_TAP_ZOOM = 2.5

interface Point {
  x: number
  y: number
}

interface View {
  scale: number
  x: number
  y: number
  animate?: boolean
}

/** Pinch, double-tap and drag to zoom and pan; a horizontal swipe at full view calls `onSwipe`. */
function ZoomPane({ children, onSwipe }: { children: React.ReactNode; onSwipe?: (delta: number) => void }) {
  const ref = useRef<HTMLDivElement>(null)
  const [view, setView] = useState<View>({ scale: 1, x: 0, y: 0 })
  const pointers = useRef(new Map<number, Point>())
  // Snapshot taken whenever the number of fingers changes, so moves are measured from a stable origin.
  const start = useRef<{ view: View; pointers: Point[]; time: number; multi: boolean } | null>(null)
  const lastTap = useRef(0)

  function local(e: React.PointerEvent): Point {
    const r = ref.current!.getBoundingClientRect()
    return { x: e.clientX - r.left, y: e.clientY - r.top }
  }

  function clamp(scale: number, x: number, y: number, animate = false): View {
    const w = ref.current!.clientWidth
    const h = ref.current!.clientHeight
    const s = Math.min(MAX_ZOOM, Math.max(1, scale))
    return { scale: s, x: Math.min(0, Math.max(w - s * w, x)), y: Math.min(0, Math.max(h - s * h, y)), animate }
  }

  function snapshot(multi: boolean) {
    start.current = { view, pointers: [...pointers.current.values()], time: Date.now(), multi }
  }

  function onPointerDown(e: React.PointerEvent) {
    e.currentTarget.setPointerCapture(e.pointerId)
    pointers.current.set(e.pointerId, local(e))
    snapshot(pointers.current.size > 1)
  }

  function onPointerMove(e: React.PointerEvent) {
    if (!pointers.current.has(e.pointerId) || !start.current) return
    pointers.current.set(e.pointerId, local(e))
    const s0 = start.current
    const now = [...pointers.current.values()]
    if (now.length >= 2 && s0.pointers.length >= 2) {
      const [a0, b0] = s0.pointers
      const [a, b] = now
      const mid0 = { x: (a0.x + b0.x) / 2, y: (a0.y + b0.y) / 2 }
      const mid = { x: (a.x + b.x) / 2, y: (a.y + b.y) / 2 }
      const scale = s0.view.scale * (Math.hypot(a.x - b.x, a.y - b.y) / Math.max(1, Math.hypot(a0.x - b0.x, a0.y - b0.y)))
      // Keep the image point that was under the fingers' midpoint under it.
      const cx = (mid0.x - s0.view.x) / s0.view.scale
      const cy = (mid0.y - s0.view.y) / s0.view.scale
      setView(clamp(scale, mid.x - cx * scale, mid.y - cy * scale))
    } else if (now.length === 1 && s0.view.scale > 1) {
      const p0 = s0.pointers[0]
      setView(clamp(s0.view.scale, s0.view.x + now[0].x - p0.x, s0.view.y + now[0].y - p0.y))
    }
  }

  function onPointerUp(e: React.PointerEvent) {
    if (!pointers.current.has(e.pointerId)) return
    const p = local(e)
    pointers.current.delete(e.pointerId)
    const s0 = start.current
    if (s0 && !s0.multi && s0.pointers.length === 1 && e.type === 'pointerup') {
      const dx = p.x - s0.pointers[0].x
      const dy = p.y - s0.pointers[0].y
      if (Math.hypot(dx, dy) < 10 && Date.now() - s0.time < 300) {
        if (Date.now() - lastTap.current < 300) {
          lastTap.current = 0
          const v = s0.view
          if (v.scale > 1) setView({ scale: 1, x: 0, y: 0, animate: true })
          else {
            const cx = (p.x - v.x) / v.scale
            const cy = (p.y - v.y) / v.scale
            setView(clamp(DOUBLE_TAP_ZOOM, p.x - cx * DOUBLE_TAP_ZOOM, p.y - cy * DOUBLE_TAP_ZOOM, true))
          }
        } else lastTap.current = Date.now()
      } else if (onSwipe && s0.view.scale === 1 && Math.abs(dx) > 50 && Math.abs(dx) > 1.5 * Math.abs(dy)) {
        onSwipe(dx < 0 ? 1 : -1)
      }
    }
    if (pointers.current.size === 0) start.current = null
    else snapshot(true)
  }

  return (
    <div
      ref={ref}
      className={`touch-none ${view.scale > 1 ? 'cursor-grab active:cursor-grabbing' : 'cursor-zoom-in'}`}
      onPointerDown={onPointerDown}
      onPointerMove={onPointerMove}
      onPointerUp={onPointerUp}
      onPointerCancel={onPointerUp}
    >
      <div
        className={view.animate ? 'transition-transform duration-200' : undefined}
        style={{ transform: `translate(${view.x}px, ${view.y}px) scale(${view.scale})`, transformOrigin: '0 0' }}
      >
        {children}
      </div>
    </div>
  )
}
