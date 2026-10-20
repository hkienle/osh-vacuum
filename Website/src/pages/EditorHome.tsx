import { ExternalLink, ImageOff, LoaderCircle, LogOut, Pencil, Plus, Trash } from 'lucide-react'
import { useEffect, useState } from 'react'
import { Link, useNavigate } from 'react-router-dom'
import { GuideMeta } from '@/components/GuideMeta'
import { PageShell } from '@/components/Layout'
import { useEditorAuth } from '@/editor/EditorGate'
import { api, ApiError } from '@/lib/api'
import { uid } from '@/lib/id'
import type { GuideSummary } from '@/lib/types'

export function EditorHome() {
  const navigate = useNavigate()
  const auth = useEditorAuth()
  const [guides, setGuides] = useState<GuideSummary[] | null>(null)
  const [error, setError] = useState('')
  const [creating, setCreating] = useState(false)

  const handleError = (e: unknown) => {
    if (e instanceof ApiError && e.status === 401) return auth.expire()
    setError(e instanceof Error ? e.message : String(e))
  }

  useEffect(() => {
    document.title = 'Editor — caznic build'
    api.listGuides(true).then(setGuides, handleError)
  }, [])

  async function create() {
    setCreating(true)
    try {
      const guide = await api.createGuide({
        title: 'New assembly guide',
        product: 'caznic ξ v1',
        difficulty: 'moderate',
        published: false,
        components: [],
        steps: [{ id: uid(), title: '', images: [], bullets: [], parts: [] }],
      })
      navigate(`/edit/${guide.id}`)
    } catch (e) {
      handleError(e)
      setCreating(false)
    }
  }

  async function remove(g: GuideSummary) {
    if (!confirm(`Delete “${g.title}”? This cannot be undone.`)) return
    try {
      await api.deleteGuide(g.id)
      setGuides((list) => list?.filter((x) => x.id !== g.id) ?? null)
    } catch (e) {
      handleError(e)
    }
  }

  return (
    <PageShell>
      <div className="flex flex-wrap items-end justify-between gap-4 pt-6 pb-8">
        <div className="flex flex-col gap-3">
          <span className="eyebrow">Editor</span>
          <h1 className="text-3xl font-bold tracking-tight">Your guides</h1>
        </div>
        <div className="flex gap-2">
          {auth.passwordRequired && (
            <button className="btn" onClick={auth.signOut}>
              <LogOut className="size-4" /> Sign out
            </button>
          )}
          <button className="btn btn-primary" onClick={create} disabled={creating}>
            {creating ? <LoaderCircle className="size-4 animate-spin" /> : <Plus className="size-4" />} New guide
          </button>
        </div>
      </div>

      {error && <p className="panel mb-6 p-4 text-sm text-red-500">{error}</p>}

      <div className="panel divide-y divide-border overflow-hidden">
        {guides === null && !error && (
          <div className="flex justify-center p-10 text-muted-foreground">
            <LoaderCircle className="size-5 animate-spin" />
          </div>
        )}
        {guides?.length === 0 && (
          <p className="p-10 text-center text-muted-foreground">No guides yet. Create your first one.</p>
        )}
        {guides?.map((g) => (
          <div key={g.id} className="flex items-center gap-4 p-4 transition hover:bg-muted/40">
            <Link to={`/edit/${g.id}`} className="flex min-w-0 flex-1 items-center gap-4">
              <div className="h-14 w-20 shrink-0 overflow-hidden rounded-md border border-border bg-white">
                {g.coverImage ? (
                  <img src={g.coverImage} alt="" className="size-full object-cover" />
                ) : (
                  <div className="flex size-full items-center justify-center bg-muted text-muted-foreground">
                    <ImageOff className="size-4 opacity-50" />
                  </div>
                )}
              </div>
              <div className="flex min-w-0 flex-col gap-1">
                <div className="flex items-center gap-2">
                  <span className="truncate font-medium">{g.title}</span>
                  <span
                    className={`rounded-full px-2 py-0.5 text-[11px] font-medium ${
                      g.published
                        ? 'bg-emerald-500/10 text-emerald-600 dark:text-emerald-400'
                        : 'bg-amber-500/10 text-amber-600 dark:text-amber-400'
                    }`}
                  >
                    {g.published ? 'Published' : 'Draft'}
                  </span>
                </div>
                <GuideMeta difficulty={g.difficulty} duration={g.duration} stepCount={g.stepCount} />
              </div>
            </Link>
            <div className="flex shrink-0 items-center gap-1">
              <Link to={`/guide/${g.slug}`} target="_blank" className="btn-icon" title="Open guide">
                <ExternalLink className="size-4" />
              </Link>
              <Link to={`/edit/${g.id}`} className="btn-icon" title="Edit">
                <Pencil className="size-4" />
              </Link>
              <button className="btn-icon hover:text-red-500" onClick={() => remove(g)} title="Delete">
                <Trash className="size-4" />
              </button>
            </div>
          </div>
        ))}
      </div>
    </PageShell>
  )
}
