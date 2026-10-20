import { ArrowLeft, ArrowRight, LayoutGrid } from 'lucide-react'
import { useEffect, useState } from 'react'
import { Link } from 'react-router-dom'
import { api, guidePath } from '@/lib/api'
import type { Guide, GuideSummary } from '@/lib/types'

/**
 * Previous / next buttons between the guides of one product. The order is the guide list's
 * order (product, then title with numeric collation), so a numbered series reads in build order.
 * On an earlier version, the links go to the same version of the other guides where it exists.
 */
export function SeriesNav({
  guide,
  archived = false,
  action,
  search = '',
}: {
  guide: Guide
  archived?: boolean
  /** Turns the next button into a call to action, e.g. "Assemble your Caznic"; the next guide's title becomes its subline. */
  action?: string
  /** Appended to the next guide's address, e.g. the build configuration. */
  search?: string
}) {
  const [series, setSeries] = useState<GuideSummary[] | null>(null)

  useEffect(() => {
    setSeries(null)
    if (!guide.product) return
    api.listGuides().then(
      (all) => setSeries(all.filter((g) => g.product === guide.product)),
      () => setSeries([]),
    )
  }, [guide.id, guide.product])

  const index = series?.findIndex((g) => g.id === guide.id) ?? -1
  if (!series || index < 0 || series.length < 2) return null
  const prev = series[index - 1]
  const next = series[index + 1]
  const link = (g: GuideSummary) =>
    guidePath(g.slug, archived && g.version !== guide.version && g.versions.includes(guide.version) ? guide.version : undefined)

  if (action && next && !prev) {
    return (
      <nav className="mt-6" aria-label="Guide series">
        <Link
          to={`${link(next)}${search}`}
          // A plain white button. Outline and glow only appear while the pointer is over it, and follow the cursor.
          className="group relative isolate block rounded-2xl [--mx:50%] [--my:50%]"
          onPointerMove={(event) => {
            const box = event.currentTarget.getBoundingClientRect()
            event.currentTarget.style.setProperty('--mx', `${event.clientX - box.left}px`)
            event.currentTarget.style.setProperty('--my', `${event.clientY - box.top}px`)
          }}
        >
          <span
            aria-hidden
            className="pointer-events-none invisible absolute -inset-3 -z-20 rounded-[2rem] opacity-0 blur-2xl transition-opacity duration-300 group-hover:visible group-hover:opacity-65"
            style={{ background: 'radial-gradient(220px circle at calc(var(--mx) + 0.75rem) calc(var(--my) + 0.75rem), var(--color-neon), transparent 70%)' }}
          />
          <span
            aria-hidden
            className="pointer-events-none invisible absolute -inset-0.5 -z-10 rounded-[calc(1rem+2px)] bg-gradient-to-br from-neon via-neon/60 to-neon-2 opacity-0 transition-opacity duration-300 group-hover:visible group-hover:opacity-100 group-hover:shadow-xl group-hover:shadow-neon/30"
          >
            <span
              className="absolute inset-0 rounded-[calc(1rem+2px)]"
              style={{ background: 'radial-gradient(130px circle at calc(var(--mx) + 2px) calc(var(--my) + 2px), rgb(255 255 255 / 0.8), transparent 70%)' }}
            />
          </span>
          <span className="relative flex items-center justify-between gap-4 rounded-2xl bg-foreground px-6 py-6 text-background sm:px-8">
            <span className="min-w-0">
              <span className="block text-2xl font-semibold tracking-tight sm:text-3xl">{action}</span>
              <span className="mt-1 block truncate text-sm opacity-70">Start with {next.title}</span>
            </span>
            <ArrowRight className="size-7 shrink-0 transition group-hover:translate-x-1" />
          </span>
        </Link>
      </nav>
    )
  }

  return (
    <nav className="mt-6 grid gap-4 sm:grid-cols-2" aria-label="Guide series">
      {prev ? (
        <Link
          to={link(prev)}
          className="panel group flex items-center gap-4 p-5 transition hover:border-foreground/25"
        >
          <ArrowLeft className="size-5 shrink-0 text-muted-foreground transition group-hover:-translate-x-0.5 group-hover:text-foreground" />
          <span className="min-w-0">
            <span className="block text-xs tracking-[0.14em] text-muted-foreground uppercase">Previous</span>
            <span className="block truncate font-semibold">{prev.title}</span>
          </span>
        </Link>
      ) : (
        <span className="hidden sm:block" />
      )}
      {next ? (
        <Link
          to={link(next)}
          className="group flex items-center justify-end gap-4 rounded-2xl bg-foreground p-5 text-right text-background transition hover:bg-foreground/85"
        >
          <span className="min-w-0">
            <span className="block text-xs tracking-[0.14em] uppercase opacity-70">Next step</span>
            <span className="block truncate font-semibold">{next.title}</span>
          </span>
          <ArrowRight className="size-5 shrink-0 transition group-hover:translate-x-0.5" />
        </Link>
      ) : (
        <Link
          to="/"
          className="group flex items-center justify-end gap-4 rounded-2xl bg-foreground p-5 text-right text-background transition hover:bg-foreground/85"
        >
          <span className="min-w-0">
            <span className="block text-xs tracking-[0.14em] uppercase opacity-70">Build complete</span>
            <span className="block truncate font-semibold">Back to all guides</span>
          </span>
          <LayoutGrid className="size-5 shrink-0" />
        </Link>
      )}
    </nav>
  )
}
