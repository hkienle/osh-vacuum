import { forwardRef, type ReactNode, type SVGProps } from 'react'
import { markHex } from '@/lib/colors'
import { usePicture } from '@/lib/theme'
import type { Annotation, MarkColor, StepImage } from '@/lib/types'

export const strokeWidthFor = (w: number, h: number) => Math.max(w, h) * 0.0065

interface ShapeProps {
  annotation: Annotation
  width: number
  height: number
  emphasized?: boolean
  dimmed?: boolean
  interactive?: boolean
  onPointerDown?: (e: React.PointerEvent<SVGGElement>) => void
}

function geometry(a: Annotation, W: number, H: number, sw: number) {
  switch (a.type) {
    case 'circle':
      return { kind: 'circle' as const, cx: a.cx * W, cy: a.cy * H, r: Math.max(a.r * W, sw * 2) }
    case 'rect': {
      const x = Math.min(a.x, a.x + a.w) * W
      const y = Math.min(a.y, a.y + a.h) * H
      return { kind: 'rect' as const, x, y, w: Math.abs(a.w) * W, h: Math.abs(a.h) * H }
    }
    case 'arrow': {
      const x1 = a.x1 * W
      const y1 = a.y1 * H
      const x2 = a.x2 * W
      const y2 = a.y2 * H
      const len = Math.hypot(x2 - x1, y2 - y1) || 1
      const ux = (x2 - x1) / len
      const uy = (y2 - y1) / len
      const headLen = Math.min(sw * 5, len * 0.6)
      const headHalf = sw * 2.6
      const bx = x2 - ux * headLen
      const by = y2 - uy * headLen
      const head = [
        [x2, y2],
        [bx - uy * headHalf, by + ux * headHalf],
        [bx + uy * headHalf, by - ux * headHalf],
      ]
      return { kind: 'arrow' as const, x1, y1, bx, by, head: head.map((p) => p.join(',')).join(' ') }
    }
  }
}

export function AnnotationShape({
  annotation,
  width,
  height,
  emphasized,
  dimmed,
  interactive,
  onPointerDown,
}: ShapeProps) {
  const base = strokeWidthFor(width, height)
  const sw = emphasized ? base * 1.45 : base
  const color = markHex(annotation.color)
  const g = geometry(annotation, width, height, base)
  // A thin white edge on both sides separates the mark from dark parts without covering them.
  const outline = { stroke: 'rgba(255,255,255,0.9)', strokeWidth: sw * 1.6, fill: 'none' }
  const main = { stroke: color, strokeWidth: sw, fill: 'none' }
  const hit = { stroke: 'transparent', strokeWidth: Math.max(sw * 6, 14), fill: 'none' }

  let shapes: ReactNode
  if (g.kind === 'circle') {
    shapes = [outline, main, ...(interactive ? [hit] : [])].map((p, i) => (
      <circle key={i} cx={g.cx} cy={g.cy} r={g.r} {...p} />
    ))
  } else if (g.kind === 'rect') {
    shapes = [outline, main, ...(interactive ? [hit] : [])].map((p, i) => (
      <rect key={i} x={g.x} y={g.y} width={g.w} height={g.h} rx={base * 1.6} {...p} />
    ))
  } else {
    shapes = (
      <>
        <line x1={g.x1} y1={g.y1} x2={g.bx} y2={g.by} {...outline} strokeLinecap="round" />
        <polygon points={g.head} fill={outline.stroke} stroke={outline.stroke} strokeWidth={sw * 0.6} strokeLinejoin="round" />
        <line x1={g.x1} y1={g.y1} x2={g.bx} y2={g.by} {...main} strokeLinecap="round" />
        <polygon points={g.head} fill={color} stroke={color} strokeWidth={sw * 0.3} strokeLinejoin="round" />
        {interactive && <line x1={g.x1} y1={g.y1} x2={g.bx} y2={g.by} {...hit} />}
      </>
    )
  }

  return (
    <g
      onPointerDown={onPointerDown}
      style={{
        opacity: dimmed ? 0.22 : 1,
        transition: 'opacity 150ms ease',
        pointerEvents: interactive ? 'stroke' : 'none',
        cursor: interactive ? 'move' : undefined,
      }}
    >
      {shapes}
    </g>
  )
}

interface AnnotatedImageProps extends Omit<SVGProps<SVGSVGElement>, 'ref'> {
  image: StepImage
  highlight?: MarkColor | null
  /** Frame aspect ratio (width / height); defaults to the image's own ratio. */
  aspect?: number
  renderAnnotations?: (image: StepImage) => ReactNode
  children?: ReactNode
}

/**
 * Draws the photo and its annotations inside one SVG coordinate space, so marks
 * stay aligned with the image at every size.
 */
export const AnnotatedImage = forwardRef<SVGSVGElement, AnnotatedImageProps>(function AnnotatedImage(
  { image, highlight, aspect, renderAnnotations, children, className = '', style, ...rest },
  ref,
) {
  const W = image.width || 1600
  const H = image.height || 1200
  const src = usePicture(image.src, image.darkSrc)
  return (
    <svg
      ref={ref}
      viewBox={`0 0 ${W} ${H}`}
      preserveAspectRatio="xMidYMid meet"
      className={`block h-auto w-full select-none ${className}`}
      style={{ aspectRatio: aspect ?? W / H, ...style }}
      role="img"
      {...rest}
    >
      <image href={src} x={0} y={0} width={W} height={H} preserveAspectRatio="xMidYMid meet" />
      {renderAnnotations
        ? renderAnnotations(image)
        : image.annotations.map((a) => (
            <AnnotationShape
              key={a.id}
              annotation={a}
              width={W}
              height={H}
              emphasized={highlight === a.color}
              dimmed={Boolean(highlight) && highlight !== a.color}
            />
          ))}
      {children}
    </svg>
  )
})

/** Frame ratio used for every image in a step, so switching thumbnails never shifts the layout. */
export function frameAspect(images: StepImage[]): number {
  const first = images[0]
  if (!first?.width || !first?.height) return 4 / 3
  return Math.min(2, Math.max(1, first.width / first.height))
}
