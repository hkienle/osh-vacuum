import { useRef, useState } from 'react'
import { AnnotatedImage, AnnotationShape, strokeWidthFor } from '@/components/AnnotatedImage'
import { uid } from '@/lib/id'
import type { Annotation, AnnotationType, MarkColor, StepImage } from '@/lib/types'

export type Tool = 'select' | AnnotationType

interface Point {
  x: number
  y: number
}

type Drag =
  | { mode: 'create'; id: string; start: Point; moved: boolean }
  | { mode: 'move'; id: string; start: Point; original: Annotation }
  | { mode: 'handle'; id: string; handle: string; original: Annotation }

interface Props {
  image: StepImage
  aspect: number
  tool: Tool
  color: MarkColor
  selectedId: string | null
  highlight: MarkColor | null
  onSelect: (id: string | null) => void
  onChange: (annotations: Annotation[], coalesce?: string) => void
}

const clamp = (v: number) => Math.min(1, Math.max(0, v))

function translate(a: Annotation, dx: number, dy: number): Annotation {
  switch (a.type) {
    case 'circle':
      return { ...a, cx: clamp(a.cx + dx), cy: clamp(a.cy + dy) }
    case 'rect':
      return { ...a, x: a.x + dx, y: a.y + dy }
    case 'arrow':
      return { ...a, x1: a.x1 + dx, y1: a.y1 + dy, x2: a.x2 + dx, y2: a.y2 + dy }
  }
}

/** Rects drawn right-to-left or bottom-to-top get stored with positive size. */
function normalize(a: Annotation): Annotation {
  if (a.type !== 'rect') return a
  return {
    ...a,
    x: Math.min(a.x, a.x + a.w),
    y: Math.min(a.y, a.y + a.h),
    w: Math.abs(a.w),
    h: Math.abs(a.h),
  }
}

function handles(a: Annotation): { key: string; x: number; y: number }[] {
  switch (a.type) {
    case 'circle':
      return [{ key: 'r', x: a.cx + a.r, y: a.cy }]
    case 'rect':
      return [
        { key: 'nw', x: a.x, y: a.y },
        { key: 'ne', x: a.x + a.w, y: a.y },
        { key: 'sw', x: a.x, y: a.y + a.h },
        { key: 'se', x: a.x + a.w, y: a.y + a.h },
      ]
    case 'arrow':
      return [
        { key: 'tail', x: a.x1, y: a.y1 },
        { key: 'head', x: a.x2, y: a.y2 },
      ]
  }
}

function dragHandle(a: Annotation, handle: string, p: Point, aspect: number): Annotation {
  switch (a.type) {
    case 'circle': {
      const dx = p.x - a.cx
      const dy = (p.y - a.cy) / aspect
      return { ...a, r: Math.max(0.005, Math.hypot(dx, dy)) }
    }
    case 'rect': {
      const right = a.x + a.w
      const bottom = a.y + a.h
      const x = handle.includes('w') ? p.x : a.x
      const y = handle.includes('n') ? p.y : a.y
      const r = handle.includes('e') ? p.x : right
      const b = handle.includes('s') ? p.y : bottom
      return { ...a, x, y, w: r - x, h: b - y }
    }
    case 'arrow':
      return handle === 'tail' ? { ...a, x1: p.x, y1: p.y } : { ...a, x2: p.x, y2: p.y }
  }
}

function createAt(type: AnnotationType, id: string, color: MarkColor, p: Point): Annotation {
  if (type === 'circle') return { id, type, color, cx: p.x, cy: p.y, r: 0 }
  if (type === 'rect') return { id, type, color, x: p.x, y: p.y, w: 0, h: 0 }
  return { id, type, color, x1: p.x, y1: p.y, x2: p.x, y2: p.y }
}

/** Default size when a drawing tool is clicked instead of dragged. */
function defaultShape(a: Annotation, aspect: number): Annotation {
  if (a.type === 'circle') return { ...a, r: 0.05 }
  if (a.type === 'rect') return { ...a, x: a.x - 0.08, y: a.y - 0.06 * aspect, w: 0.16, h: 0.12 * aspect }
  return { ...a, x1: a.x2 - 0.1, y1: a.y2 - 0.1 * aspect }
}

function sizeFrom(a: Annotation, start: Point, p: Point, aspect: number): Annotation {
  if (a.type === 'circle') return { ...a, r: Math.hypot(p.x - start.x, (p.y - start.y) / aspect) }
  if (a.type === 'rect') return { ...a, w: p.x - start.x, h: p.y - start.y }
  return { ...a, x2: p.x, y2: p.y }
}

export function AnnotationCanvas({ image, aspect, tool, color, selectedId, highlight, onSelect, onChange }: Props) {
  const svgRef = useRef<SVGSVGElement>(null)
  const [drag, setDrag] = useState<Drag | null>(null)
  const W = image.width || 1600
  const H = image.height || 1200
  const imageAspect = W / H
  const sw = strokeWidthFor(W, H)

  function toPoint(e: React.PointerEvent): Point {
    const svg = svgRef.current!
    const pt = svg.createSVGPoint()
    pt.x = e.clientX
    pt.y = e.clientY
    const p = pt.matrixTransform(svg.getScreenCTM()!.inverse())
    return { x: clamp(p.x / W), y: clamp(p.y / H) }
  }

  function capture(e: React.PointerEvent) {
    try {
      svgRef.current!.setPointerCapture(e.pointerId)
    } catch {
      // Pointer already released (e.g. very fast click); dragging still works inside the image.
    }
  }

  const update = (id: string, fn: (a: Annotation) => Annotation, coalesce: string) =>
    onChange(
      image.annotations.map((a) => (a.id === id ? fn(a) : a)),
      coalesce,
    )

  function onBackgroundDown(e: React.PointerEvent<SVGSVGElement>) {
    if (e.button !== 0) return
    if (tool === 'select') {
      onSelect(null)
      return
    }
    const p = toPoint(e)
    const id = uid()
    capture(e)
    onChange([...image.annotations, createAt(tool, id, color, p)], `draw-${id}`)
    onSelect(id)
    setDrag({ mode: 'create', id, start: p, moved: false })
  }

  function onShapeDown(e: React.PointerEvent, a: Annotation) {
    if (e.button !== 0) return
    e.stopPropagation()
    capture(e)
    onSelect(a.id)
    setDrag({ mode: 'move', id: a.id, start: toPoint(e), original: a })
  }

  function onHandleDown(e: React.PointerEvent, a: Annotation, handle: string) {
    e.stopPropagation()
    capture(e)
    setDrag({ mode: 'handle', id: a.id, handle, original: a })
  }

  function onMove(e: React.PointerEvent) {
    if (!drag) return
    const p = toPoint(e)
    if (drag.mode === 'create') {
      if (!drag.moved) setDrag({ ...drag, moved: true })
      update(drag.id, (a) => sizeFrom(a, drag.start, p, imageAspect), `draw-${drag.id}`)
    } else if (drag.mode === 'move') {
      update(drag.id, () => translate(drag.original, p.x - drag.start.x, p.y - drag.start.y), `move-${drag.id}`)
    } else {
      update(drag.id, () => dragHandle(drag.original, drag.handle, p, imageAspect), `handle-${drag.id}`)
    }
  }

  function onUp() {
    if (!drag) return
    if (drag.mode === 'create') {
      update(
        drag.id,
        (a) => {
          const tiny =
            !drag.moved ||
            (a.type === 'circle' && a.r < 0.008) ||
            (a.type === 'rect' && Math.abs(a.w) < 0.01 && Math.abs(a.h) < 0.01) ||
            (a.type === 'arrow' && Math.hypot(a.x2 - a.x1, a.y2 - a.y1) < 0.015)
          return normalize(tiny ? defaultShape(a, imageAspect) : a)
        },
        `draw-${drag.id}`,
      )
    } else {
      update(drag.id, normalize, `${drag.mode}-${drag.id}`)
    }
    setDrag(null)
  }

  const selected = image.annotations.find((a) => a.id === selectedId)
  const handleR = sw * 2.2

  return (
    <AnnotatedImage
      ref={svgRef}
      image={image}
      aspect={aspect}
      className={`touch-none ${tool === 'select' ? '' : 'cursor-crosshair'}`}
      onPointerDown={onBackgroundDown}
      onPointerMove={onMove}
      onPointerUp={onUp}
      onPointerCancel={onUp}
      renderAnnotations={(img) =>
        img.annotations.map((a) => (
          <AnnotationShape
            key={a.id}
            annotation={a}
            width={W}
            height={H}
            interactive
            emphasized={a.id === selectedId || highlight === a.color}
            dimmed={Boolean(highlight) && highlight !== a.color}
            onPointerDown={(e) => onShapeDown(e, a)}
          />
        ))
      }
    >
      {selected &&
        handles(selected).map((h) => (
          <circle
            key={h.key}
            cx={h.x * W}
            cy={h.y * H}
            r={handleR}
            fill="white"
            stroke="#0b0d12"
            strokeWidth={sw * 0.6}
            style={{ cursor: h.key === 'r' ? 'ew-resize' : 'grab' }}
            onPointerDown={(e) => onHandleDown(e, selected, h.key)}
          />
        ))}
    </AnnotatedImage>
  )
}
