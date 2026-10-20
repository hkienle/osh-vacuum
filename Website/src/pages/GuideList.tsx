import { ArrowRight, ImageOff } from 'lucide-react'
import { useEffect, useState } from 'react'
import { Link } from 'react-router-dom'
import { GuideMeta } from '@/components/GuideMeta'
import { PageShell } from '@/components/Layout'
import { api } from '@/lib/api'
import { usePicture } from '@/lib/theme'
import type { GuideSummary } from '@/lib/types'

function GuideCard({ guide }: { guide: GuideSummary }) {
  const cover = usePicture(guide.coverImage, guide.coverImageDark)
  return (
    <Link
      to={`/guide/${guide.slug}`}
      className="panel group flex flex-col overflow-hidden transition hover:border-foreground/25 hover:shadow-xl hover:shadow-neon/5"
    >
      <div className="aspect-[4/3] overflow-hidden border-b border-border bg-picture">
        {cover ? (
          <img
            src={cover}
            alt=""
            className="size-full object-cover transition duration-500 group-hover:scale-[1.03]"
            loading="lazy"
          />
        ) : (
          <div className="flex size-full items-center justify-center bg-muted text-muted-foreground">
            <ImageOff className="size-8 opacity-50" />
          </div>
        )}
      </div>
      <div className="flex flex-1 flex-col gap-3 p-5">
        <span className="flex flex-wrap items-baseline justify-between gap-x-3 text-xs text-muted-foreground">
          {guide.product && <span className="tracking-[0.18em] uppercase">{guide.product}</span>}
          <span className="tabular-nums">v{guide.version}</span>
        </span>
        <h2 className="text-lg leading-snug font-semibold">{guide.title}</h2>
        {guide.summary && <p className="line-clamp-3 text-sm leading-relaxed text-muted-foreground">{guide.summary}</p>}
        <div className="mt-auto flex items-end justify-between gap-3 pt-2">
          <GuideMeta difficulty={guide.difficulty} duration={guide.duration} stepCount={guide.stepCount} />
          <ArrowRight className="size-4 shrink-0 text-muted-foreground transition group-hover:translate-x-0.5 group-hover:text-foreground" />
        </div>
      </div>
    </Link>
  )
}

/** The guide a build starts with: choose the options and download the files to print. */
function FeaturedGuide({ guide }: { guide: GuideSummary }) {
  const cover = usePicture(guide.coverImage, guide.coverImageDark)
  return (
    <Link
      to={`/guide/${guide.slug}`}
      className="group relative mb-10 block overflow-hidden rounded-2xl bg-gradient-to-br from-neon via-neon/60 to-neon-2 p-px transition hover:shadow-2xl hover:shadow-neon/20"
    >
      <div className="grid overflow-hidden rounded-[calc(1rem-1px)] bg-card md:grid-cols-[minmax(0,5fr)_minmax(0,6fr)]">
        <div className="flex flex-col gap-4 p-6 sm:p-8">
          <span className="eyebrow self-start border-neon/30 bg-neon/10 text-neon">Start here</span>
          <h2 className="text-3xl font-bold tracking-tight sm:text-4xl">{guide.title}</h2>
          {guide.summary && <p className="text-base leading-relaxed text-muted-foreground">{guide.summary}</p>}
          <p className="text-sm text-muted-foreground">
            The assembly guides below then show only the steps for the build you chose.
          </p>
          <span className="btn btn-primary mt-auto self-start">
            Configure your build
            <ArrowRight className="size-4 transition group-hover:translate-x-0.5" />
          </span>
        </div>
        <div className="aspect-[4/3] overflow-hidden border-t border-border bg-picture md:aspect-auto md:border-t-0 md:border-l">
          {cover ? (
            <img
              src={cover}
              alt=""
              className="size-full object-cover transition duration-500 group-hover:scale-[1.03]"
            />
          ) : (
            <div className="flex size-full items-center justify-center bg-muted text-muted-foreground">
              <ImageOff className="size-8 opacity-50" />
            </div>
          )}
        </div>
      </div>
    </Link>
  )
}

export function GuideList() {
  const [guides, setGuides] = useState<GuideSummary[] | null>(null)
  const [error, setError] = useState('')

  useEffect(() => {
    document.title = 'caznic build — Assembly guides'
    api.listGuides().then(setGuides, (e: Error) => setError(e.message))
  }, [])

  const featured = guides?.filter((g) => (g.printCount ?? 0) > 0) ?? []
  const rest = guides?.filter((g) => !featured.includes(g)) ?? []

  return (
    <PageShell>
      <section className="flex flex-col gap-5 pt-10 pb-14 sm:pt-16">
        <span className="eyebrow">Assembly guides</span>
        <h1 className="max-w-3xl text-4xl font-bold tracking-tight sm:text-5xl">
          Build it <span className="text-gradient">step by step.</span>
        </h1>
        <p className="max-w-2xl text-lg leading-relaxed text-muted-foreground">
          Illustrated, step-by-step instructions for assembling the caznic open hardware vacuum — every part, every
          screw, every connector.
        </p>
      </section>

      {error && <p className="panel p-6 text-sm text-red-500">Could not load guides: {error}</p>}

      {guides && guides.length === 0 && (
        <p className="panel p-10 text-center text-muted-foreground">No guides have been published yet.</p>
      )}

      {featured.map((g) => (
        <FeaturedGuide key={g.id} guide={g} />
      ))}

      <div className="grid gap-6 sm:grid-cols-2 lg:grid-cols-3">
        {guides === null &&
          !error &&
          Array.from({ length: 3 }, (_, i) => <div key={i} className="panel aspect-[4/5] animate-pulse" />)}
        {rest.map((g) => (
          <GuideCard key={g.id} guide={g} />
        ))}
      </div>
    </PageShell>
  )
}
