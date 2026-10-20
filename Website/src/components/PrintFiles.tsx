import { ArrowRight, ChevronRight, Download, SlidersHorizontal } from 'lucide-react'
import { useId, useState } from 'react'
import { Link } from 'react-router-dom'
import { configQuery } from '@/lib/config'
import { usePicture } from '@/lib/theme'
import type { BuildConfig, Configurator, ConfigOption, PrintFile } from '@/lib/types'
import { StepHeading } from './StepView'

const GROUPS = [
  { id: 'upper', title: 'Part 1 · Upper dust bin', guide: 'upper-dust-bin' },
  { id: 'lower', title: 'Part 2 · Lower dust bin', guide: 'lower-dust-bin' },
  { id: 'core', title: 'Part 3 · Core', guide: 'core-assembly' },
  { id: 'lid', title: 'Part 4 · Lid', guide: 'lid-assembly' },
  { id: 'final', title: 'Part 5 · Final assembly', guide: 'main-assembly' },
] as const

/** The configurator option that adds this part, when the part is tied to one. */
function optionOf(file: PrintFile, configurators: Configurator[]): ConfigOption | undefined {
  if (!file.when) return undefined
  for (const configurator of configurators) {
    const option = configurator.options.find((o) => o.id === file.when)
    if (option) return option
  }
  return undefined
}

/** The name of the option that adds a part, e.g. "LED insert"; shown when the part name does not already say it. */
function choiceOf(file: PrintFile, configurators: Configurator[]) {
  if (!file.when) return null
  return optionOf(file, configurators)?.name ?? file.when
}

/** The part on its own, on the left of a download row, switching with the theme like the choice lists. */
function PrintThumb({ file }: { file: PrintFile }) {
  const src = usePicture(file.image, file.imageDark)
  if (!src) return null
  return <img src={src} alt="" className="size-20 shrink-0 rounded-lg bg-picture object-cover" />
}

/** How many of a part to print: once per slot for a single insert, once per pair for a paired one. */
function copiesOf(file: PrintFile, config: BuildConfig, configurators: Configurator[]) {
  const base = file.copies ?? 1
  if (!file.when) return base
  const configurator = configurators.find((c) => c.options.some((o) => o.id === file.when))
  if (!configurator) return base
  const option = configurator.options.find((item) => item.id === file.when)
  const uses = option?.pair
    ? configurator.pairs.filter((pair) => pair.slots.every((key) => config[key] === file.when)).length
    : configurator.slots.filter((slot) => config[slot.key] === file.when).length
  return base * Math.max(1, uses)
}

/**
 * STEP and 3MF downloads for the reader's configuration. A file with `when` appears only when that
 * option is chosen in a slot.
 */
export function PrintFiles({
  prints,
  config,
  configurators,
  step,
}: {
  prints: PrintFile[]
  config: BuildConfig
  configurators: Configurator[]
  /** Shown as this step of the guide (0-based). */
  step?: number
}) {
  // In the configurator each group starts collapsed: the list is long, and Download all covers most visits.
  const collapsible = step === undefined
  const [open, setOpen] = useState<ReadonlySet<string>>(new Set())
  const baseId = useId()
  const toggle = (id: string) =>
    setOpen((prev) => {
      const next = new Set(prev)
      if (!next.delete(id)) next.add(id)
      return next
    })
  const chosen = new Set(Object.values(config))
  const visible = prints.filter((file) => !file.when || chosen.has(file.when))
  const names = visible.flatMap((file) => [`${file.id}.step`, `${file.id}.3mf`])
  const query = configQuery(configurators, config)

  return (
    <section className="mb-14 scroll-mt-8" id={step === undefined ? undefined : `step-${step + 1}`}>
      <div className="mb-4 flex flex-wrap items-end justify-between gap-3">
        <div>
          {step === undefined ? (
            <h2 className="text-xl font-semibold">
              Files to print
              <span className="ml-2 text-sm font-normal text-muted-foreground">
                {visible.length} {visible.length === 1 ? 'part' : 'parts'}
              </span>
            </h2>
          ) : (
            <StepHeading index={step} title="Download the files to print" />
          )}
          <p className={`max-w-2xl text-sm leading-relaxed text-muted-foreground ${step === undefined ? 'mt-1' : '-mt-2'}`}>
            Each part is a STEP solid and a 3MF mesh in millimetres, centered on the bed, grouped by the assembly it
            goes into. The{' '}
            <span className="rounded bg-neon/10 px-1 font-medium text-foreground ring-1 ring-neon/30 ring-inset">
              highlighted
            </span>{' '}
            parts follow your choices above.
          </p>
        </div>
        <a className="btn btn-primary" href={`/api/prints.zip?files=${names.join(',')}`} download>
          <Download className="size-4" />
          Download all
        </a>
      </div>
      <div className="panel divide-y divide-border">
        {GROUPS.map((group) => {
          const files = visible.filter((file) => file.group === group.id)
          if (files.length === 0) return null
          const expanded = !collapsible || open.has(group.id)
          const listId = `${baseId}-${group.id}`
          const fromChoices = files.filter((file) => file.when).length
          return (
            <div key={group.id} className="p-5 sm:p-6">
              <div className={`flex flex-wrap items-baseline justify-between gap-x-4 gap-y-1 ${expanded ? 'mb-2' : ''}`}>
                <h3 className="text-sm font-semibold tracking-[0.14em] text-muted-foreground uppercase">
                  {collapsible ? (
                    <button
                      type="button"
                      className="-ml-1 inline-flex items-center gap-1.5 rounded-md px-1 text-left uppercase tracking-[0.14em] hover:text-foreground"
                      aria-expanded={expanded}
                      aria-controls={listId}
                      onClick={() => toggle(group.id)}
                    >
                      <ChevronRight className={`size-4 shrink-0 transition-transform ${expanded ? 'rotate-90' : ''}`} aria-hidden />
                      {group.title}
                      <span className="text-xs font-normal tracking-normal text-muted-foreground normal-case">
                        {files.length} {files.length === 1 ? 'part' : 'parts'}
                        {fromChoices > 0 && !expanded ? `, ${fromChoices} from your choices` : ''}
                      </span>
                    </button>
                  ) : (
                    group.title
                  )}
                </h3>
                <Link
                  to={`/guide/${group.guide}${query}`}
                  className="inline-flex items-center gap-1 text-sm font-medium text-foreground hover:underline"
                >
                  Assembly guide
                  <ArrowRight className="size-3.5" />
                </Link>
              </div>
              <ul id={listId} className="-mx-3 flex flex-col gap-1" hidden={!expanded}>
                {files.map((file) => {
                  const choice = choiceOf(file, configurators)
                  return (
                    <li
                      key={file.id}
                      className={`flex flex-wrap items-center gap-x-4 gap-y-2 rounded-lg px-3 py-2.5 ${
                        choice ? 'bg-neon/10 ring-1 ring-neon/30 ring-inset' : ''
                      }`}
                    >
                      <PrintThumb file={file} />
                      <span
                        className={`min-w-10 rounded-md px-2 py-0.5 text-center text-sm font-semibold tabular-nums ${
                          choice ? 'bg-card' : 'bg-muted'
                        }`}
                      >
                        {copiesOf(file, config, configurators)}×
                      </span>
                      <div className="min-w-0 flex-1">
                        <div className="flex flex-wrap items-center gap-x-2 gap-y-1 font-medium">
                          {file.name}
                          {choice && !file.name.startsWith(choice) && (
                            <span className="inline-flex items-center gap-1 rounded-full bg-neon/15 px-2 py-0.5 text-xs font-medium text-neon">
                              <SlidersHorizontal className="size-3" aria-hidden />
                              {choice}
                            </span>
                          )}
                        </div>
                        {file.note && <div className="text-sm text-muted-foreground">{file.note}</div>}
                      </div>
                      <div className="flex gap-2">
                        <a className="btn h-8 px-2.5 text-xs" href={file.step} download>
                          STEP
                        </a>
                        <a className="btn h-8 px-2.5 text-xs" href={file.model} download>
                          3MF
                        </a>
                      </div>
                    </li>
                  )
                })}
              </ul>
            </div>
          )
        })}
      </div>
    </section>
  )
}
