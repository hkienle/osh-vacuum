import {
  ArrowDown,
  ArrowLeft,
  ArrowRight,
  ArrowUp,
  Circle,
  Copy,
  GitBranch,
  ImagePlus,
  LoaderCircle,
  MessageSquarePlus,
  MousePointer2,
  MoveUpRight,
  Package,
  Square,
  Trash,
  Wrench,
} from 'lucide-react'
import { useEffect, useRef, useState, type DragEvent } from 'react'
import { AnnotatedImage, frameAspect } from '@/components/AnnotatedImage'
import { api, readImageSize } from '@/lib/api'
import { MARK_COLORS, markHex } from '@/lib/colors'
import { uid } from '@/lib/id'
import type { Annotation, Component, MarkColor, Step, StepImage } from '@/lib/types'
import { AnnotationCanvas, type Tool } from './AnnotationCanvas'
import { BulletsEditor } from './BulletsEditor'

interface Props {
  step: Step
  index: number
  total: number
  /** When the step is shown, if only for some configurations. */
  condition?: string
  components: Component[]
  onUpdate: (update: (step: Step) => Step, coalesce?: string) => void
  onMove: (dir: -1 | 1) => void
  onDuplicate: () => void
  onDelete: () => void
  onError: (message: string) => void
}

const TOOLS: { key: Tool; label: string; icon: typeof Circle; shortcut: string }[] = [
  { key: 'select', label: 'Select & move', icon: MousePointer2, shortcut: 'V' },
  { key: 'circle', label: 'Circle', icon: Circle, shortcut: 'C' },
  { key: 'rect', label: 'Rectangle', icon: Square, shortcut: 'R' },
  { key: 'arrow', label: 'Arrow', icon: MoveUpRight, shortcut: 'A' },
]

const isTyping = () => {
  const el = document.activeElement
  return el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement || el instanceof HTMLSelectElement
}

export function StepEditor({ step, index, total, condition, components, onUpdate, onMove, onDuplicate, onDelete, onError }: Props) {
  const [activeImage, setActiveImage] = useState(0)
  const [tool, setTool] = useState<Tool>('circle')
  const [color, setColor] = useState<MarkColor>('red')
  const [selectedId, setSelectedId] = useState<string | null>(null)
  const [highlight, setHighlight] = useState<MarkColor | null>(null)
  const [uploading, setUploading] = useState(0)
  const [dropping, setDropping] = useState(false)
  const fileInput = useRef<HTMLInputElement>(null)

  const imageIndex = Math.min(activeImage, Math.max(0, step.images.length - 1))
  const image = step.images[imageIndex]
  const aspect = frameAspect(step.images)
  const selected = image?.annotations.find((a) => a.id === selectedId) ?? null

  useEffect(() => {
    setActiveImage(0)
    setSelectedId(null)
  }, [step.id])

  const patch = (p: Partial<Step>, coalesce?: string) => onUpdate((s) => ({ ...s, ...p }), coalesce)

  const setImage = (id: string, fn: (img: StepImage) => StepImage, coalesce?: string) =>
    patch({ images: step.images.map((img) => (img.id === id ? fn(img) : img)) }, coalesce)

  const setAnnotations = (annotations: Annotation[], coalesce?: string) =>
    image && setImage(image.id, (img) => ({ ...img, annotations }), coalesce)

  const deleteSelected = () => {
    if (!image || !selectedId) return
    setAnnotations(image.annotations.filter((a) => a.id !== selectedId))
    setSelectedId(null)
  }

  const pickColor = (c: MarkColor) => {
    setColor(c)
    if (selected && image) setAnnotations(image.annotations.map((a) => (a.id === selected.id ? { ...a, color: c } : a)))
  }

  const selectAnnotation = (id: string | null) => {
    setSelectedId(id)
    const a = image?.annotations.find((x) => x.id === id)
    if (a) setColor(a.color)
  }

  const addBulletForSelected = () => {
    if (!selected) return
    patch({ bullets: [...step.bullets, { id: uid(), kind: 'step', color: selected.color, level: 0, text: '' }] })
  }

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (isTyping() || e.metaKey || e.ctrlKey || e.altKey) return
      if ((e.key === 'Delete' || e.key === 'Backspace') && selectedId) {
        e.preventDefault()
        deleteSelected()
      } else if (e.key === 'Escape') setSelectedId(null)
      else {
        const t = TOOLS.find((x) => x.shortcut.toLowerCase() === e.key.toLowerCase())
        if (t) setTool(t.key)
      }
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  })

  async function addFiles(files: FileList | File[]) {
    const list = [...files].filter((f) => f.type.startsWith('image/'))
    if (!list.length) return
    setUploading((n) => n + list.length)
    const added: StepImage[] = []
    for (const file of list) {
      try {
        const { url } = await api.upload(file)
        const size = await readImageSize(url)
        added.push({ id: uid(), src: url, ...size, annotations: [] })
      } catch (e) {
        onError(e instanceof Error ? e.message : 'Upload failed')
      } finally {
        setUploading((n) => n - 1)
      }
    }
    if (added.length) {
      onUpdate((s) => ({ ...s, images: [...s.images, ...added] }))
      setActiveImage(step.images.length)
    }
  }

  function onDrop(e: DragEvent) {
    e.preventDefault()
    setDropping(false)
    if (e.dataTransfer.files.length) addFiles(e.dataTransfer.files)
  }

  function moveImage(i: number, dir: -1 | 1) {
    const images = [...step.images]
    const [img] = images.splice(i, 1)
    images.splice(i + dir, 0, img)
    patch({ images })
    setActiveImage(i + dir)
  }

  function removeImage(i: number) {
    if (step.images[i].annotations.length && !confirm('Remove this image and its annotations?')) return
    patch({ images: step.images.filter((_, j) => j !== i) })
    setActiveImage(Math.max(0, i - 1))
  }

  const partIds = new Map(step.parts.map((p) => [p.componentId, p.quantity]))
  const togglePart = (c: Component) =>
    patch({
      parts: partIds.has(c.id)
        ? step.parts.filter((p) => p.componentId !== c.id)
        : [...step.parts, { componentId: c.id, quantity: 1 }],
    })
  const setPartQty = (id: string, quantity: number) =>
    patch(
      { parts: step.parts.map((p) => (p.componentId === id ? { ...p, quantity: Math.max(1, quantity || 1) } : p)) },
      `qty-${id}`,
    )

  return (
    <div className="flex flex-col gap-6">
      {condition && (
        <p className="-mb-3 flex items-center gap-2 text-sm text-muted-foreground">
          <GitBranch className="size-4 text-neon" /> Only for: {condition}
        </p>
      )}
      <div className="flex flex-wrap items-center gap-3">
        <span className="text-xl font-semibold whitespace-nowrap text-muted-foreground">Step {index + 1}</span>
        <input
          className="input h-11 min-w-48 flex-1 text-lg font-medium"
          placeholder="Step title, e.g. “Remove the pentalobe screws”"
          value={step.title}
          onChange={(e) => patch({ title: e.target.value }, `title-${step.id}`)}
        />
        <div className="flex items-center">
          <button className="btn-icon" disabled={index === 0} onClick={() => onMove(-1)} title="Move step up">
            <ArrowUp className="size-4" />
          </button>
          <button className="btn-icon" disabled={index === total - 1} onClick={() => onMove(1)} title="Move step down">
            <ArrowDown className="size-4" />
          </button>
          <button className="btn-icon" onClick={onDuplicate} title="Duplicate step">
            <Copy className="size-4" />
          </button>
          <button className="btn-icon hover:text-red-500" onClick={onDelete} title="Delete step">
            <Trash className="size-4" />
          </button>
        </div>
      </div>

      <div className="grid gap-6 xl:grid-cols-[minmax(0,7fr)_minmax(0,5fr)]">
        <div
          className="flex min-w-0 flex-col gap-3"
          onDragOver={(e) => {
            if (e.dataTransfer.types.includes('Files')) {
              e.preventDefault()
              setDropping(true)
            }
          }}
          onDragLeave={() => setDropping(false)}
          onDrop={onDrop}
        >
          {image && (
            <div className="flex flex-wrap items-center gap-2">
              <div className="flex rounded-lg border border-border bg-card p-0.5">
                {TOOLS.map((t) => (
                  <button
                    key={t.key}
                    type="button"
                    onClick={() => setTool(t.key)}
                    className={`flex size-8 items-center justify-center rounded-md transition ${
                      tool === t.key ? 'bg-foreground text-background' : 'text-muted-foreground hover:bg-muted hover:text-foreground'
                    }`}
                    title={`${t.label} (${t.shortcut})`}
                    aria-pressed={tool === t.key}
                  >
                    <t.icon className="size-4" />
                  </button>
                ))}
              </div>
              <div className="flex items-center gap-1 rounded-lg border border-border bg-card p-1">
                {MARK_COLORS.map((c) => (
                  <button
                    key={c.key}
                    type="button"
                    onClick={() => pickColor(c.key)}
                    className={`size-6 rounded-full transition ${
                      color === c.key ? 'scale-110 ring-2 ring-foreground ring-offset-2 ring-offset-card' : 'hover:scale-110'
                    }`}
                    style={{ backgroundColor: c.hex }}
                    title={c.label}
                    aria-label={c.label}
                    aria-pressed={color === c.key}
                  />
                ))}
              </div>
              {selected && (
                <div className="flex items-center gap-1">
                  <button type="button" className="btn h-8 px-2.5 text-xs" onClick={addBulletForSelected}>
                    <MessageSquarePlus className="size-3.5" /> Describe
                  </button>
                  <button type="button" className="btn btn-danger h-8 px-2.5 text-xs" onClick={deleteSelected}>
                    <Trash className="size-3.5" /> Delete mark
                  </button>
                </div>
              )}
            </div>
          )}

          <div
            className={`panel relative overflow-hidden bg-white transition ${dropping ? 'ring-2 ring-neon' : ''}`}
          >
            {image ? (
              <AnnotationCanvas
                image={image}
                aspect={aspect}
                tool={tool}
                color={color}
                selectedId={selectedId}
                highlight={highlight}
                onSelect={selectAnnotation}
                onChange={setAnnotations}
              />
            ) : (
              <button
                type="button"
                onClick={() => fileInput.current?.click()}
                className="flex w-full flex-col items-center justify-center gap-3 bg-card text-muted-foreground transition hover:text-foreground"
                style={{ aspectRatio: 4 / 3 }}
              >
                {uploading ? <LoaderCircle className="size-8 animate-spin" /> : <ImagePlus className="size-8" />}
                <span className="text-sm">Drop images here or click to upload</span>
              </button>
            )}
          </div>

          <div className="flex flex-wrap items-start gap-2">
            {step.images.map((img, i) => (
              <div key={img.id} className="group relative">
                <button
                  type="button"
                  onClick={() => {
                    setActiveImage(i)
                    setSelectedId(null)
                  }}
                  className={`block w-28 overflow-hidden rounded-lg border-2 bg-white ${
                    i === imageIndex ? 'border-neon' : 'border-transparent opacity-75 hover:opacity-100'
                  }`}
                >
                  <AnnotatedImage image={img} aspect={aspect} />
                </button>
                <div className="absolute inset-x-1 bottom-1 flex justify-between opacity-0 transition group-hover:opacity-100">
                  <span className="flex rounded-md bg-black/60 text-white">
                    <button className="p-1 disabled:opacity-30" disabled={i === 0} onClick={() => moveImage(i, -1)} title="Move left">
                      <ArrowLeft className="size-3.5" />
                    </button>
                    <button
                      className="p-1 disabled:opacity-30"
                      disabled={i === step.images.length - 1}
                      onClick={() => moveImage(i, 1)}
                      title="Move right"
                    >
                      <ArrowRight className="size-3.5" />
                    </button>
                  </span>
                  <button className="rounded-md bg-black/60 p-1 text-white hover:bg-red-600" onClick={() => removeImage(i)} title="Remove image">
                    <Trash className="size-3.5" />
                  </button>
                </div>
              </div>
            ))}
            {step.images.length > 0 && (
              <button
                type="button"
                onClick={() => fileInput.current?.click()}
                className="flex w-28 flex-col items-center justify-center gap-1 rounded-lg border-2 border-dashed border-border text-xs text-muted-foreground transition hover:border-foreground/30 hover:text-foreground"
                style={{ aspectRatio: aspect }}
              >
                {uploading ? <LoaderCircle className="size-5 animate-spin" /> : <ImagePlus className="size-5" />}
                Add image
              </button>
            )}
            <input
              ref={fileInput}
              type="file"
              accept="image/jpeg,image/png,image/webp,image/gif,image/avif"
              multiple
              hidden
              onChange={(e) => {
                if (e.target.files) addFiles(e.target.files)
                e.target.value = ''
              }}
            />
          </div>
          {image && (
            <p className="text-xs text-muted-foreground">
              Drag on the image to draw · click a mark to select, drag to move, pull the white handles to resize ·{' '}
              <kbd className="font-mono">Del</kbd> removes the selected mark
            </p>
          )}
        </div>

        <div className="flex min-w-0 flex-col gap-6">
          <section>
            <h3 className="label">Instructions</h3>
            <BulletsEditor
              step={step}
              onChange={(bullets, coalesce) => patch({ bullets }, coalesce)}
              onHighlight={setHighlight}
            />
          </section>

          <section>
            <h3 className="label">Parts & tools used in this step</h3>
            {components.length === 0 ? (
              <p className="text-sm text-muted-foreground">Add parts and tools under “Parts & tools” to list them here.</p>
            ) : (
              <div className="flex flex-col gap-1">
                {components.map((c) => {
                  const on = partIds.has(c.id)
                  return (
                    <label
                      key={c.id}
                      className={`flex items-center gap-3 rounded-lg px-2 py-1.5 text-sm transition hover:bg-muted ${on ? '' : 'text-muted-foreground'}`}
                    >
                      <input type="checkbox" checked={on} onChange={() => togglePart(c)} className="size-4 accent-[var(--neon)]" />
                      {c.kind === 'tool' ? <Wrench className="size-3.5 shrink-0" /> : <Package className="size-3.5 shrink-0" />}
                      <span className="min-w-0 flex-1 truncate">{c.name || 'Unnamed'}</span>
                      {on && c.kind === 'part' && (
                        <input
                          type="number"
                          min={1}
                          className="input h-7 w-16 px-2 py-0 text-right"
                          value={partIds.get(c.id)}
                          onChange={(e) => setPartQty(c.id, Number(e.target.value))}
                          onClick={(e) => e.preventDefault()}
                          aria-label={`Quantity of ${c.name}`}
                        />
                      )}
                    </label>
                  )
                })}
              </div>
            )}
          </section>

          {step.images.some((img) => img.annotations.length) && (
            <section>
              <h3 className="label">Marks in this step</h3>
              <div className="flex flex-wrap gap-1.5">
                {MARK_COLORS.filter((c) => step.images.some((img) => img.annotations.some((a) => a.color === c.key))).map((c) => {
                  const described = step.bullets.some((b) => b.kind === 'step' && b.color === c.key)
                  return (
                    <span
                      key={c.key}
                      className="inline-flex items-center gap-1.5 rounded-full border border-border px-2 py-0.5 text-xs"
                      onMouseEnter={() => setHighlight(c.key)}
                      onMouseLeave={() => setHighlight(null)}
                    >
                      <span className="size-2.5 rounded-full" style={{ backgroundColor: markHex(c.key) }} />
                      {c.label}
                      {!described && <span className="text-amber-600 dark:text-amber-400">· no bullet</span>}
                    </span>
                  )
                })}
              </div>
            </section>
          )}
        </div>
      </div>
    </div>
  )
}
