import { ChevronLeft, History, Pencil } from 'lucide-react'
import { useEffect, useState } from 'react'
import { Link, useNavigate, useParams } from 'react-router-dom'
import { GuideContent } from '@/components/GuideContent'
import { PageShell } from '@/components/Layout'
import { SeriesNav } from '@/components/SeriesNav'
import { api, guidePath } from '@/lib/api'
import type { Guide, GuideVersion } from '@/lib/types'

const formatDate = (iso?: string) =>
  iso ? new Date(iso).toLocaleDateString('en-GB', { day: 'numeric', month: 'short', year: 'numeric' }) : ''

export function GuideView() {
  const { slug = '', version } = useParams()
  const navigate = useNavigate()
  const [guide, setGuide] = useState<Guide | null>(null)
  const [versions, setVersions] = useState<GuideVersion[]>([])
  const [error, setError] = useState('')
  const [canEdit, setCanEdit] = useState(false)

  useEffect(() => {
    setGuide(null)
    setError('')
    api.getGuide(slug, version).then(
      (g) => {
        setGuide(g)
        document.title = `${g.title}${version ? ` (v${g.version})` : ''} — caznic build`
      },
      (e: Error) => setError(e.message),
    )
  }, [slug, version])

  useEffect(() => {
    api.listVersions(slug).then(setVersions, () => setVersions([]))
    api.auth().then((a) => setCanEdit(a.authorized), () => setCanEdit(false))
  }, [slug])

  useEffect(() => {
    if (!guide || !location.hash) return
    document.getElementById(location.hash.slice(1))?.scrollIntoView()
  }, [guide])

  const latest = versions.find((v) => v.current)
  const archived = Boolean(guide && latest && guide.version !== latest.version)
  const showing = versions.find((v) => guide && v.version === guide.version)

  return (
    <PageShell>
      <div className="flex flex-wrap items-center justify-between gap-x-4 gap-y-2 text-sm">
        <Link to="/" className="inline-flex items-center gap-1 text-muted-foreground hover:text-foreground">
          <ChevronLeft className="size-4" /> All guides
        </Link>
        <div className="flex items-center gap-4">
          {guide && versions.length > 1 && (
            <label className="inline-flex items-center gap-1.5 text-muted-foreground">
              <History className="size-3.5" />
              <span className="sr-only">Manual version</span>
              <select
                className="cursor-pointer bg-transparent text-foreground/80 outline-none hover:text-foreground"
                value={guide.version}
                onChange={(e) => {
                  const v = versions.find((x) => x.version === e.target.value)
                  if (v) navigate(guidePath(guide.slug, v.current ? undefined : v.version))
                }}
              >
                {versions.map((v) => (
                  <option key={v.version} value={v.version}>
                    Version {v.version}
                    {v.current ? ' (latest)' : ''}
                  </option>
                ))}
              </select>
            </label>
          )}
          {guide && canEdit && !archived && (
            <Link
              to={`/edit/${guide.id}`}
              className="inline-flex items-center gap-1.5 text-muted-foreground hover:text-foreground"
            >
              <Pencil className="size-3.5" /> Edit guide
            </Link>
          )}
        </div>
      </div>

      {guide && archived && latest && (
        <div className="mt-6 flex flex-col gap-3 rounded-2xl border border-amber-500/30 bg-amber-500/10 p-4 text-sm sm:flex-row sm:items-center sm:justify-between">
          <p className="text-foreground/85">
            You are viewing <strong>version {guide.version}</strong> of this manual
            {showing?.releasedAt ? `, replaced on ${formatDate(showing.releasedAt)}` : ''}. Use it if your parts were
            printed from that version; newer parts may differ.
          </p>
          <Link to={guidePath(guide.slug)} className="btn shrink-0">
            Go to latest (v{latest.version})
          </Link>
        </div>
      )}

      {error && <p className="panel mt-8 p-10 text-center text-muted-foreground">{error}</p>}
      {!guide && !error && <div className="panel mt-8 h-96 animate-pulse" />}
      {guide && (
        <>
          <GuideContent guide={guide} />
          {!guide.prints?.length && <SeriesNav guide={guide} archived={archived} />}
        </>
      )}
    </PageShell>
  )
}
