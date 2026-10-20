import { ChevronDown, ChevronUp, CircleCheck, Package, Settings2, Wrench } from 'lucide-react'
import { useEffect, useMemo, useRef, useState, type RefObject } from 'react'
import { Link } from 'react-router-dom'
import { configQuery, configuratorsOf, configureGuide, useSyncConfig } from '@/lib/config'
import { usePicture } from '@/lib/theme'
import type { BuildConfig, Component, Configurator, Guide } from '@/lib/types'
import { ConfigWizard } from './ConfigWizard'
import { GuideMeta } from './GuideMeta'
import { RichText } from './RichText'
import { StepView } from './StepView'

function ComponentTable({
  title,
  icon: Icon,
  items,
  columns = 1,
}: {
  title: string
  icon: typeof Package
  items: Component[]
  columns?: 1 | 2
}) {
  if (items.length === 0) return null
  const half = Math.ceil(items.length / 2)
  // Stacked on small screens, the first half still needs its last separator.
  const lists =
    columns === 2
      ? [
          { items: items.slice(0, half), last: 'sm:last:border-b-0' },
          { items: items.slice(half), last: 'last:border-b-0' },
        ]
      : [{ items, last: 'last:border-b-0' }]
  return (
    <div className="panel p-5 sm:p-6">
      <h3 className="mb-4 flex items-center gap-2 text-sm font-semibold tracking-[0.14em] text-muted-foreground uppercase">
        <Icon className="size-4" /> {title}
      </h3>
      <div className={columns === 2 ? 'sm:grid sm:grid-cols-2 sm:gap-x-12' : undefined}>
        {lists.map((list, i) => (
          <ul key={i}>
            {list.items.map((c) => (
              <li key={c.id} className={`flex items-start gap-4 border-b border-border py-2.5 ${list.last}`}>
                {c.kind === 'part' && (
                  <span className="min-w-10 rounded-md bg-muted px-2 py-0.5 text-center text-sm font-semibold tabular-nums">
                    {c.quantity}×
                  </span>
                )}
                <div className="min-w-0">
                  <div className="font-medium">{c.name}</div>
                  {c.note && <div className="text-sm text-muted-foreground">{c.note}</div>}
                </div>
              </li>
            ))}
          </ul>
        ))}
      </div>
    </div>
  )
}

/** Floating step counter with previous/next buttons, for small screens where the step index is far away. */
function StepNavigator({ count, container }: { count: number; container: RefObject<HTMLDivElement | null> }) {
  const [current, setCurrent] = useState(0)
  const [visible, setVisible] = useState(false)

  useEffect(() => {
    const update = () => {
      const line = innerHeight / 3
      const box = container.current?.getBoundingClientRect()
      // Hidden above the first step and once the guide's end (done note, series links) is in view.
      const show = Boolean(box && box.top <= line && box.bottom >= innerHeight * 0.75)
      setVisible(show)
      if (!show) return
      let idx = 0
      for (let i = 1; i < count; i++) {
        const top = document.getElementById(`step-${i + 1}`)?.getBoundingClientRect().top
        if (top === undefined || top > line) break
        idx = i
      }
      setCurrent(idx)
    }
    update()
    window.addEventListener('scroll', update, { passive: true })
    window.addEventListener('resize', update)
    return () => {
      window.removeEventListener('scroll', update)
      window.removeEventListener('resize', update)
    }
  }, [count, container])

  const go = (id: string) => document.getElementById(id)?.scrollIntoView({ behavior: 'smooth' })
  const button =
    'flex size-11 items-center justify-center text-foreground/75 transition hover:text-foreground disabled:opacity-30'

  return (
    <div
      className={`pointer-events-none fixed inset-x-0 bottom-[max(1rem,env(safe-area-inset-bottom))] z-40 flex justify-center transition duration-200 lg:hidden ${
        visible ? '' : 'translate-y-4 opacity-0'
      }`}
      aria-hidden={!visible}
    >
      <nav
        className={`flex items-center rounded-full border border-border bg-card/90 shadow-lg backdrop-blur ${visible ? 'pointer-events-auto' : ''}`}
        aria-label="Step navigation"
      >
        <button
          type="button"
          className={button}
          onClick={() => go(current > 0 ? `step-${current}` : 'steps')}
          aria-label="Previous step"
          tabIndex={visible ? 0 : -1}
        >
          <ChevronUp className="size-5" />
        </button>
        <button
          type="button"
          className="h-11 px-1 text-sm font-medium tabular-nums"
          onClick={() => go('steps')}
          aria-label="Show all steps"
          tabIndex={visible ? 0 : -1}
        >
          Step {current + 1} / {count}
        </button>
        <button
          type="button"
          className={button}
          onClick={() => go(`step-${current + 2}`)}
          disabled={current >= count - 1}
          aria-label="Next step"
          tabIndex={visible ? 0 : -1}
        >
          <ChevronDown className="size-5" />
        </button>
      </nav>
    </div>
  )
}

/** The configuration page, where the choices that shape this manual are made. */
const CONFIGURATION_GUIDE = '/guide/lid-configuration'

/** What this manual is built for, with a way back to the configuration. The choices live in the address and in local storage. */
function ConfigurationNote({ configurators, config }: { configurators: Configurator[]; config: BuildConfig }) {
  const choices = configurators.flatMap((configurator) =>
    configurator.slots.map((slot) => {
      const option = configurator.options.find((o) => o.id === config[slot.key])
      const label = configurator.slots.length > 1 ? `${slot.name} slot` : configurator.title
      return `${label}: ${option?.name ?? config[slot.key]}`
    }),
  )
  return (
    <section className="panel mb-14 flex flex-wrap items-center justify-between gap-3 p-4 sm:px-5" aria-label="Your configuration">
      <div className="min-w-0">
        <h2 className="text-sm font-semibold">Built for your configuration</h2>
        <p className="mt-0.5 text-sm text-muted-foreground">{choices.join(' · ')}</p>
      </div>
      <Link to={`${CONFIGURATION_GUIDE}${configQuery(configurators, config)}`} className="btn">
        <Settings2 className="size-4" /> Change configuration
      </Link>
    </section>
  )
}

export function GuideContent({ guide }: { guide: Guide }) {
  const configurators = useMemo(() => configuratorsOf(guide), [guide])
  const config = useSyncConfig(configurators)
  const prints = guide.prints?.length ? guide.prints : null
  const { steps, components } = useMemo(() => configureGuide(guide, config), [guide, config])
  const parts = components.filter((c) => c.kind === 'part')
  const tools = components.filter((c) => c.kind === 'tool')
  const first = steps.find((s) => s.images.length)?.images[0]
  const cover = usePicture(guide.coverImage, guide.coverImageDark) || usePicture(first?.src, first?.darkSrc)
  const stepsRef = useRef<HTMLDivElement>(null)

  return (
    <article>
      <header className="grid items-center gap-8 pt-6 pb-12 lg:grid-cols-[minmax(0,6fr)_minmax(0,5fr)] lg:pt-10">
        <div className="flex flex-col gap-5">
          <div className="flex flex-wrap items-center gap-2">
            {guide.product && <span className="eyebrow">{guide.product}</span>}
            {guide.version && <span className="eyebrow tracking-[0.12em] normal-case">Version {guide.version}</span>}
            {!guide.published && (
              <span className="eyebrow border-amber-500/30 bg-amber-500/10 text-amber-600 dark:text-amber-400">Draft</span>
            )}
          </div>
          <h1 className="text-3xl font-bold tracking-tight sm:text-4xl lg:text-5xl">{guide.title || 'Untitled guide'}</h1>
          {guide.summary && <p className="text-lg leading-relaxed text-muted-foreground">{guide.summary}</p>}
          <GuideMeta difficulty={guide.difficulty} duration={guide.duration} stepCount={steps.length} />
        </div>
        {cover && (
          <div className="panel overflow-hidden bg-picture">
            <img src={cover} alt="" className="aspect-[4/3] w-full object-cover" />
          </div>
        )}
      </header>

      {guide.introduction && (
        <section className="mb-10 max-w-3xl text-[15px] leading-relaxed text-foreground/85">
          <h2 className="mb-3 text-xl font-semibold">Introduction</h2>
          <RichText text={guide.introduction} />
        </section>
      )}

      {prints ? (
        <ConfigWizard configurators={configurators} prints={prints} guide={guide} />
      ) : (
        configurators.length > 0 && <ConfigurationNote configurators={configurators} config={config} />
      )}

      {(parts.length > 0 || tools.length > 0) && (
        <section className="mb-14">
          <h2 className="mb-4 text-xl font-semibold">What you need</h2>
          {/* A long parts list beside a short tools list leaves a tall empty column, so the tools move above and the parts span the page in two columns. */}
          {parts.length > 6 ? (
            <div className="flex flex-col gap-5">
              <ComponentTable title="Tools" icon={Wrench} items={tools} />
              <ComponentTable title="Parts" icon={Package} items={parts} columns={2} />
            </div>
          ) : (
            <div className="grid gap-5 md:grid-cols-2">
              <ComponentTable title="Parts" icon={Package} items={parts} />
              <ComponentTable title="Tools" icon={Wrench} items={tools} />
            </div>
          )}
        </section>
      )}

      {steps.length > 1 && (
        <nav id="steps" className="mb-14 scroll-mt-8" aria-label="Steps">
          <h2 className="mb-3 text-sm font-semibold tracking-[0.14em] text-muted-foreground uppercase">Steps</h2>
          <ol className="grid gap-x-6 text-sm sm:grid-cols-2 sm:gap-y-1.5 lg:grid-cols-3">
            {steps.map((s, i) => (
              <li key={s.id}>
                <a href={`#step-${i + 1}`} className="group flex gap-2 py-1.5 text-foreground/75 hover:text-foreground sm:py-0">
                  <span className="w-6 shrink-0 text-right text-muted-foreground tabular-nums">{i + 1}</span>
                  <span className="group-hover:underline group-hover:underline-offset-4">{s.title || 'Untitled step'}</span>
                </a>
              </li>
            ))}
          </ol>
        </nav>
      )}

      <div ref={stepsRef} className="flex flex-col divide-y divide-border">
        {steps.map((step, i) => (
          <div key={step.id} className="py-12 first:pt-0">
            <StepView step={step} index={i} components={components} />
          </div>
        ))}
      </div>
      {steps.length > 1 && <StepNavigator count={steps.length} container={stepsRef} />}

      {steps.length > 0 && (
        <section className="panel mt-6 flex items-center gap-4 p-6">
          <CircleCheck className="size-8 shrink-0 text-emerald-500" />
          <div>
            <h2 className="text-lg font-semibold">Done!</h2>
            <p className="text-sm text-muted-foreground">You have completed all {steps.length} steps of this guide.</p>
          </div>
        </section>
      )}
    </article>
  )
}
