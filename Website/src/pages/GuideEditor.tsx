import {
  ChevronLeft,
  Eye,
  ExternalLink,
  FileText,
  GitBranch,
  GripVertical,
  ImageOff,
  LoaderCircle,
  Package,
  Plus,
  Redo2,
  Save,
  Undo2,
  X,
} from 'lucide-react'
import { useCallback, useEffect, useMemo, useRef, useState } from 'react'
import { Link, useBlocker, useParams } from 'react-router-dom'
import { AnnotatedImage } from '@/components/AnnotatedImage'
import { GuideContent } from '@/components/GuideContent'
import { Header } from '@/components/Layout'
import { ComponentsEditor } from '@/editor/ComponentsEditor'
import { useEditorAuth } from '@/editor/EditorGate'
import { OverviewEditor } from '@/editor/OverviewEditor'
import { StepEditor } from '@/editor/StepEditor'
import { useHistory } from '@/editor/useHistory'
import { api, ApiError } from '@/lib/api'
import { configuratorsOf, describeCondition } from '@/lib/config'
import { uid } from '@/lib/id'
import type { Guide, Step } from '@/lib/types'

type Section = 'overview' | 'components' | 'preview' | { step: string }

const comparable = (g: Guide) => JSON.stringify({ ...g, updatedAt: undefined, createdAt: undefined })

const isTyping = () => {
  const el = document.activeElement
  return el instanceof HTMLInputElement || el instanceof HTMLTextAreaElement || el instanceof HTMLSelectElement
}

function cloneStep(step: Step): Step {
  return {
    ...structuredClone(step),
    id: uid(),
    title: step.title ? `${step.title} (copy)` : '',
    images: step.images.map((img) => ({
      ...structuredClone(img),
      id: uid(),
      annotations: img.annotations.map((a) => ({ ...a, id: uid() })),
    })),
    bullets: step.bullets.map((b) => ({ ...b, id: uid() })),
  }
}

const emptyStep = (): Step => ({ id: uid(), title: '', images: [], bullets: [], parts: [] })

export function GuideEditor() {
  const { id = '' } = useParams()
  const auth = useEditorAuth()
  const [loadError, setLoadError] = useState('')
  const [loaded, setLoaded] = useState(false)
  const history = useHistory<Guide | null>(null)
  const guide = history.value
  const [saved, setSaved] = useState('')
  const [saving, setSaving] = useState(false)
  const [savedCount, setSavedCount] = useState(0)
  const [section, setSection] = useState<Section>('overview')
  const [toast, setToast] = useState('')
  const dragIndex = useRef<number | null>(null)
  const [dropTarget, setDropTarget] = useState<number | null>(null)

  const dirty = useMemo(() => Boolean(guide) && comparable(guide!) !== saved, [guide, saved])

  const showError = useCallback(
    (e: unknown) => {
      if (e instanceof ApiError && e.status === 401) return auth.expire()
      setToast(e instanceof Error ? e.message : String(e))
    },
    [auth],
  )

  useEffect(() => {
    if (!toast) return
    const t = setTimeout(() => setToast(''), 5000)
    return () => clearTimeout(t)
  }, [toast])

  useEffect(() => {
    api.getGuide(id).then(
      (g) => {
        history.reset(g)
        setSaved(comparable(g))
        setLoaded(true)
      },
      (e: Error) => setLoadError(e.message),
    )
  }, [id, history.reset])

  useEffect(() => {
    if (guide) document.title = `Editing: ${guide.title} — caznic build`
  }, [guide?.title])

  const update = history.set as (fn: (g: Guide) => Guide, coalesce?: string) => void

  const save = useCallback(async () => {
    if (!guide || saving) return
    setSaving(true)
    try {
      const result = await api.saveGuide(guide)
      setSaved(comparable({ ...guide, slug: result.slug }))
      setSavedCount((n) => n + 1)
      if (result.slug !== guide.slug) update((g) => ({ ...g, slug: result.slug }))
    } catch (e) {
      showError(e)
    } finally {
      setSaving(false)
    }
  }, [guide, saving, update, showError])

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const mod = e.metaKey || e.ctrlKey
      if (!mod) return
      if (e.key.toLowerCase() === 's') {
        e.preventDefault()
        save()
      } else if (e.key.toLowerCase() === 'z' && !isTyping()) {
        e.preventDefault()
        if (e.shiftKey) history.redo()
        else history.undo()
      } else if (e.key.toLowerCase() === 'y' && !isTyping()) {
        e.preventDefault()
        history.redo()
      }
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [save, history.undo, history.redo])

  useEffect(() => {
    if (!dirty) return
    const warn = (e: BeforeUnloadEvent) => e.preventDefault()
    window.addEventListener('beforeunload', warn)
    return () => window.removeEventListener('beforeunload', warn)
  }, [dirty])

  const blocker = useBlocker(({ currentLocation, nextLocation }) => dirty && currentLocation.pathname !== nextLocation.pathname)
  useEffect(() => {
    if (blocker.state !== 'blocked') return
    if (confirm('You have unsaved changes. Leave without saving?')) blocker.proceed()
    else blocker.reset()
  }, [blocker])

  if (loadError) {
    return (
      <div className="min-h-screen">
        <Header />
        <p className="panel mx-auto mt-10 max-w-md p-8 text-center text-muted-foreground">{loadError}</p>
      </div>
    )
  }

  if (!guide || !loaded) {
    return (
      <div className="min-h-screen">
        <Header />
        <div className="flex justify-center py-32 text-muted-foreground">
          <LoaderCircle className="size-6 animate-spin" />
        </div>
      </div>
    )
  }

  const stepIndex = typeof section === 'object' ? guide.steps.findIndex((s) => s.id === section.step) : -1
  const step = stepIndex >= 0 ? guide.steps[stepIndex] : null

  const setSteps = (fn: (steps: Step[]) => Step[], coalesce?: string) =>
    update((g) => ({ ...g, steps: fn(g.steps) }), coalesce)

  const addStep = (at = guide.steps.length) => {
    const s = emptyStep()
    setSteps((steps) => [...steps.slice(0, at), s, ...steps.slice(at)])
    setSection({ step: s.id })
  }

  const moveStep = (from: number, to: number) => {
    if (from === to || to < 0 || to >= guide.steps.length) return
    setSteps((steps) => {
      const next = [...steps]
      const [s] = next.splice(from, 1)
      next.splice(to, 0, s)
      return next
    })
  }

  const deleteStep = (s: Step, i: number) => {
    const hasContent = s.images.length || s.bullets.length || s.title
    if (hasContent && !confirm(`Delete step ${i + 1}${s.title ? ` “${s.title}”` : ''}?`)) return
    setSteps((steps) => steps.filter((x) => x.id !== s.id))
    const neighbour = guide.steps[i + 1] ?? guide.steps[i - 1]
    setSection(neighbour ? { step: neighbour.id } : 'overview')
  }

  const navItem = (active: boolean) =>
    `flex w-full items-center gap-2.5 rounded-lg px-2.5 py-2 text-left text-sm transition ${
      active ? 'bg-foreground/10 font-medium text-foreground' : 'text-foreground/70 hover:bg-muted hover:text-foreground'
    }`

  return (
    <div className="min-h-screen">
      <Header wide />

      <div className="sticky top-0 z-20 border-y border-border bg-background/85 backdrop-blur-md">
        <div className="mx-auto flex max-w-[1600px] items-center gap-3 px-6 py-2.5">
          <Link to="/edit" className="btn-icon" title="All guides">
            <ChevronLeft className="size-5" />
          </Link>
          <div className="min-w-0 flex-1">
            <div className="truncate font-semibold">{guide.title || 'Untitled guide'}</div>
            <div className="text-xs text-muted-foreground">
              {saving ? 'Saving…' : dirty ? 'Unsaved changes' : 'All changes saved'}
              {!guide.published && ' · Draft'}
            </div>
          </div>
          <button className="btn-icon" onClick={history.undo} disabled={!history.canUndo} title="Undo (⌘Z)">
            <Undo2 className="size-4" />
          </button>
          <button className="btn-icon" onClick={history.redo} disabled={!history.canRedo} title="Redo (⇧⌘Z)">
            <Redo2 className="size-4" />
          </button>
          <button
            className={`btn ${section === 'preview' ? 'pill-active bg-muted' : ''}`}
            onClick={() => setSection(section === 'preview' ? 'overview' : 'preview')}
          >
            <Eye className="size-4" /> <span className="hidden sm:inline">Preview</span>
          </button>
          <a href={`/guide/${guide.slug}`} target="_blank" rel="noreferrer" className="btn hidden md:inline-flex" title="Open saved guide">
            <ExternalLink className="size-4" /> View
          </a>
          <button className="btn btn-primary" onClick={save} disabled={saving || !dirty} title="Save (⌘S)">
            {saving ? <LoaderCircle className="size-4 animate-spin" /> : <Save className="size-4" />} Save
          </button>
        </div>
      </div>

      <div className="mx-auto grid max-w-[1600px] gap-8 px-6 py-8 lg:grid-cols-[260px_minmax(0,1fr)]">
        <aside className="lg:sticky lg:top-20 lg:max-h-[calc(100vh-6rem)] lg:self-start lg:overflow-y-auto">
          <nav className="flex flex-col gap-1">
            <button className={navItem(section === 'overview')} onClick={() => setSection('overview')}>
              <FileText className="size-4 shrink-0" /> Overview
            </button>
            <button className={navItem(section === 'components')} onClick={() => setSection('components')}>
              <Package className="size-4 shrink-0" /> Parts & tools
              <span className="ml-auto text-xs text-muted-foreground">{guide.components.length}</span>
            </button>

            <div className="mt-5 mb-1 flex items-center justify-between px-2.5">
              <span className="text-xs font-medium tracking-wide text-muted-foreground uppercase">Steps</span>
              <button className="btn-icon size-7" onClick={() => addStep()} title="Add step">
                <Plus className="size-4" />
              </button>
            </div>
            <ol className="flex flex-col gap-0.5">
              {guide.steps.map((s, i) => {
                const thumb = s.images[0]
                return (
                  <li
                    key={s.id}
                    draggable
                    onDragStart={(e) => {
                      dragIndex.current = i
                      e.dataTransfer.effectAllowed = 'move'
                    }}
                    onDragOver={(e) => {
                      if (dragIndex.current === null) return
                      e.preventDefault()
                      setDropTarget(i)
                    }}
                    onDragLeave={() => setDropTarget(null)}
                    onDrop={(e) => {
                      e.preventDefault()
                      if (dragIndex.current !== null) moveStep(dragIndex.current, i)
                      dragIndex.current = null
                      setDropTarget(null)
                    }}
                    onDragEnd={() => {
                      dragIndex.current = null
                      setDropTarget(null)
                    }}
                    className={`group rounded-lg ${dropTarget === i ? 'ring-2 ring-neon/60' : ''}`}
                  >
                    <button className={navItem(stepIndex === i)} onClick={() => setSection({ step: s.id })}>
                      <GripVertical className="size-3.5 shrink-0 cursor-grab text-muted-foreground/50 group-hover:text-muted-foreground" />
                      <span className="w-5 shrink-0 text-right text-xs text-muted-foreground tabular-nums">{i + 1}</span>
                      <span className="h-7 w-10 shrink-0 overflow-hidden rounded border border-border bg-white">
                        {thumb ? (
                          <AnnotatedImage image={thumb} aspect={10 / 7} />
                        ) : (
                          <span className="flex size-full items-center justify-center bg-muted">
                            <ImageOff className="size-3 text-muted-foreground/60" />
                          </span>
                        )}
                      </span>
                      <span className="min-w-0 flex-1 truncate">{s.title || <em className="text-muted-foreground">Untitled</em>}</span>
                      {s.when && (
                        <span title={`Only for: ${describeCondition(s, configuratorsOf(guide))}`}>
                          <GitBranch className="size-3.5 shrink-0 text-neon" aria-label="Conditional step" />
                        </span>
                      )}
                    </button>
                  </li>
                )
              })}
            </ol>
            <button
              className="mt-2 flex items-center justify-center gap-2 rounded-lg border border-dashed border-border py-2 text-sm text-muted-foreground transition hover:border-foreground/30 hover:text-foreground"
              onClick={() => addStep()}
            >
              <Plus className="size-4" /> Add step
            </button>
          </nav>
        </aside>

        <main className="min-w-0">
          {section === 'overview' && <OverviewEditor guide={guide} onUpdate={update} onError={showError} savedCount={savedCount} />}
          {section === 'components' && <ComponentsEditor guide={guide} onUpdate={update} />}
          {section === 'preview' && (
            <div className="mx-auto max-w-6xl">
              <p className="mb-6 rounded-lg border border-neon/30 bg-neon/5 px-4 py-2 text-sm text-foreground/80">
                Preview of your current edits{dirty ? ' — not saved yet' : ''}.
              </p>
              <GuideContent guide={guide} />
            </div>
          )}
          {step && (
            <StepEditor
              key={step.id}
              step={step}
              index={stepIndex}
              total={guide.steps.length}
              condition={describeCondition(step, configuratorsOf(guide))}
              components={guide.components}
              onUpdate={(fn, coalesce) =>
                setSteps((steps) => steps.map((s) => (s.id === step.id ? fn(s) : s)), coalesce)
              }
              onMove={(dir) => moveStep(stepIndex, stepIndex + dir)}
              onDuplicate={() => {
                const copy = cloneStep(step)
                setSteps((steps) => [...steps.slice(0, stepIndex + 1), copy, ...steps.slice(stepIndex + 1)])
                setSection({ step: copy.id })
              }}
              onDelete={() => deleteStep(step, stepIndex)}
              onError={showError}
            />
          )}
          {typeof section === 'object' && !step && (
            <p className="text-muted-foreground">This step no longer exists.</p>
          )}
        </main>
      </div>

      {toast && (
        <div className="fixed right-6 bottom-6 z-50 flex max-w-sm items-start gap-3 rounded-xl border border-red-500/30 bg-card p-4 text-sm shadow-xl">
          <span className="flex-1 text-red-600 dark:text-red-400">{toast}</span>
          <button className="text-muted-foreground hover:text-foreground" onClick={() => setToast('')} aria-label="Dismiss">
            <X className="size-4" />
          </button>
        </div>
      )}
    </div>
  )
}
