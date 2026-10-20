import { ExternalLink, ImagePlus, LoaderCircle, Snowflake, X } from 'lucide-react'
import { useEffect, useRef, useState } from 'react'
import { DIFFICULTY_LABEL } from '@/components/GuideMeta'
import { api, guidePath } from '@/lib/api'
import type { Difficulty, Guide, GuideVersion } from '@/lib/types'
import { AutoTextarea } from './AutoTextarea'

interface Props {
  guide: Guide
  onUpdate: (update: (g: Guide) => Guide, coalesce?: string) => void
  onError: (message: string) => void
  /** Changes after every successful save, so the version list is reloaded. */
  savedCount: number
}

export function OverviewEditor({ guide, onUpdate, onError, savedCount }: Props) {
  const [uploading, setUploading] = useState(false)
  const [versions, setVersions] = useState<GuideVersion[]>([])
  const fileInput = useRef<HTMLInputElement>(null)
  const set = (patch: Partial<Guide>, coalesce?: string) => onUpdate((g) => ({ ...g, ...patch }), coalesce)
  const fallbackCover = guide.steps.find((s) => s.images.length)?.images[0]?.src

  useEffect(() => {
    api.listVersions(guide.id).then(setVersions, () => setVersions([]))
  }, [guide.id, savedCount])

  const savedVersion = versions.find((v) => v.current)?.version
  const frozen = versions.filter((v) => !v.current)
  const taken = frozen.some((v) => v.version === guide.version)

  async function uploadCover(file: File) {
    setUploading(true)
    try {
      const { url } = await api.upload(file)
      set({ coverImage: url })
    } catch (e) {
      onError(e instanceof Error ? e.message : 'Upload failed')
    } finally {
      setUploading(false)
    }
  }

  return (
    <div className="flex flex-col gap-6">
      <div>
        <h2 className="text-xl font-semibold">Overview</h2>
        <p className="text-sm text-muted-foreground">Title, summary and details shown at the top of the guide.</p>
      </div>

      <div className="panel grid gap-5 p-5 lg:grid-cols-[minmax(0,1fr)_280px]">
        <div className="flex flex-col gap-4">
          <div>
            <label className="label" htmlFor="g-title">Title</label>
            <input
              id="g-title"
              className="input text-base"
              value={guide.title}
              onChange={(e) => set({ title: e.target.value }, 'title')}
              placeholder="e.g. Controller board assembly"
            />
          </div>
          <div className="grid gap-4 sm:grid-cols-2">
            <div>
              <label className="label" htmlFor="g-product">Product</label>
              <input
                id="g-product"
                className="input"
                value={guide.product}
                onChange={(e) => set({ product: e.target.value }, 'product')}
                placeholder="caznic ξ v1"
              />
            </div>
            <div>
              <label className="label" htmlFor="g-slug">URL</label>
              <div className="flex items-center rounded-lg border border-border bg-background/60 focus-within:border-neon/60 focus-within:ring-2 focus-within:ring-neon/20">
                <span className="pl-3 text-sm whitespace-nowrap text-muted-foreground">/guide/</span>
                <input
                  id="g-slug"
                  className="w-full bg-transparent py-2 pr-3 text-sm outline-none"
                  value={guide.slug}
                  onChange={(e) => set({ slug: e.target.value.toLowerCase().replace(/[^a-z0-9-]/g, '-') }, 'slug')}
                  placeholder="auto from title"
                />
              </div>
            </div>
            <div>
              <label className="label" htmlFor="g-difficulty">Difficulty</label>
              <select
                id="g-difficulty"
                className="input"
                value={guide.difficulty}
                onChange={(e) => set({ difficulty: e.target.value as Difficulty })}
              >
                {(Object.keys(DIFFICULTY_LABEL) as Difficulty[]).map((d) => (
                  <option key={d} value={d}>
                    {DIFFICULTY_LABEL[d]}
                  </option>
                ))}
              </select>
            </div>
            <div>
              <label className="label" htmlFor="g-duration">Time required</label>
              <input
                id="g-duration"
                className="input"
                value={guide.duration}
                onChange={(e) => set({ duration: e.target.value }, 'duration')}
                placeholder="e.g. 30–45 min"
              />
            </div>
            <div>
              <label className="label" htmlFor="g-version">Version</label>
              <input
                id="g-version"
                className="input tabular-nums"
                value={guide.version}
                onChange={(e) => set({ version: e.target.value.replace(/[^0-9A-Za-z._-]/g, '') }, 'version')}
                placeholder="1.0"
              />
            </div>
          </div>
          {taken ? (
            <p className="rounded-lg border border-red-500/30 bg-red-500/10 px-3 py-2 text-sm text-red-600 dark:text-red-400">
              Version {guide.version} is already frozen. Choose a new version number.
            </p>
          ) : (
            savedVersion &&
            guide.version &&
            guide.version !== savedVersion && (
              <p className="flex gap-2 rounded-lg border border-amber-500/30 bg-amber-500/10 px-3 py-2 text-sm text-foreground/85">
                <Snowflake className="mt-0.5 size-4 shrink-0 text-amber-600 dark:text-amber-400" />
                <span>
                  Saving freezes version {savedVersion} exactly as it was last saved. It stays available at{' '}
                  <code className="text-xs">{guidePath(guide.slug, savedVersion)}</code>, and your changes from now on
                  only go into version {guide.version}.
                </span>
              </p>
            )
          )}
          <div>
            <label className="label" htmlFor="g-summary">Summary</label>
            <AutoTextarea
              id="g-summary"
              value={guide.summary}
              onChange={(e) => set({ summary: e.target.value }, 'summary')}
              placeholder="One or two sentences shown on the guide card and header."
            />
          </div>
          <div>
            <label className="label" htmlFor="g-intro">Introduction</label>
            <AutoTextarea
              id="g-intro"
              className="min-h-24"
              value={guide.introduction}
              onChange={(e) => set({ introduction: e.target.value }, 'introduction')}
              placeholder="Background, safety notes, what the builder should prepare…"
            />
          </div>
        </div>

        <div className="flex flex-col gap-4">
          <div>
            <span className="label">Cover image</span>
            <div className="relative overflow-hidden rounded-xl border border-border bg-muted">
              {guide.coverImage || fallbackCover ? (
                <img src={guide.coverImage || fallbackCover} alt="" className="aspect-[4/3] w-full object-cover" />
              ) : (
                <div className="flex aspect-[4/3] items-center justify-center text-sm text-muted-foreground">No image</div>
              )}
              {guide.coverImage && (
                <button
                  className="absolute top-2 right-2 rounded-full bg-black/60 p-1 text-white hover:bg-black/80"
                  onClick={() => set({ coverImage: '' })}
                  title="Use first step image instead"
                >
                  <X className="size-4" />
                </button>
              )}
            </div>
            <button className="btn mt-2 w-full" onClick={() => fileInput.current?.click()} disabled={uploading}>
              {uploading ? <LoaderCircle className="size-4 animate-spin" /> : <ImagePlus className="size-4" />}
              Upload cover
            </button>
            {!guide.coverImage && (
              <p className="mt-1.5 text-xs text-muted-foreground">Without a cover, the first step image is used.</p>
            )}
            <input
              ref={fileInput}
              type="file"
              accept="image/*"
              hidden
              onChange={(e) => {
                const f = e.target.files?.[0]
                if (f) uploadCover(f)
                e.target.value = ''
              }}
            />
          </div>

          <label className="flex cursor-pointer items-start gap-3 rounded-xl border border-border p-3">
            <input
              type="checkbox"
              className="mt-0.5 size-4 accent-[var(--neon)]"
              checked={guide.published}
              onChange={(e) => set({ published: e.target.checked })}
            />
            <span>
              <span className="block text-sm font-medium">Published</span>
              <span className="text-xs text-muted-foreground">Visible on the public guide list once saved.</span>
            </span>
          </label>

          <div className="rounded-xl border border-border p-3">
            <span className="block text-sm font-medium">Frozen versions</span>
            {frozen.length === 0 ? (
              <p className="mt-1 text-xs text-muted-foreground">
                None yet. When parts change, raise the version number before editing; the current version is then kept
                unchanged under its own link.
              </p>
            ) : (
              <ul className="mt-1.5 flex flex-col gap-1 text-sm">
                {frozen.map((v) => (
                  <li key={v.version}>
                    <a
                      href={guidePath(guide.slug, v.version)}
                      target="_blank"
                      rel="noreferrer"
                      className="inline-flex items-center gap-1.5 text-foreground/80 hover:text-foreground"
                    >
                      Version {v.version}
                      <ExternalLink className="size-3.5 text-muted-foreground" />
                    </a>
                  </li>
                ))}
              </ul>
            )}
          </div>
        </div>
      </div>
    </div>
  )
}
