import { ChevronLeft, ChevronRight, Info, Pencil, RotateCcw } from 'lucide-react'
import { lazy, Suspense, useEffect, useState } from 'react'
import { useSearchParams } from 'react-router-dom'
import { allowedIn, configQuery, displacedGrip, OPEN, sideEffects, useBuildConfig, useResetAll, useSyncConfig } from '@/lib/config'
import { useTheme } from '@/lib/theme'
import type { BuildConfig, Configurator, ConfigOption, Guide, PrintFile } from '@/lib/types'
import { PreviewSpinner } from './PreviewSpinner'
import { ConfirmChoice } from './ConfirmChoice'
import { OptionInfo } from './OptionInfo'
import { PrintFiles } from './PrintFiles'
import { SeriesNav } from './SeriesNav'

const LidPreview = lazy(() => import('./LidPreview'))

/** Lid steps run front, left, right, back; anything else keeps the slot list's order. */
const LID_ORDER = ['lid-front', 'lid-left', 'lid-right', 'lid-back']

type Choice = {
  title: string
  hint: string
  configurator: Configurator
  slot: string
}

/** One step per lid slot, then the battery adapter and the bayonet adapter. The middle insert is part of the default build. */
function choicesOf(configurators: Configurator[]): Choice[] {
  const lid = configurators.find((c) => c.id === 'lid')
  const choices: Choice[] = []
  if (lid) {
    const slots = [...lid.slots].sort((a, b) => LID_ORDER.indexOf(a.key) - LID_ORDER.indexOf(b.key))
    for (const slot of slots) {
      choices.push({
        title: `${slot.name} slot`,
        hint: `Choose what goes in the ${slot.name.toLowerCase()} slot.`,
        configurator: lid,
        slot: slot.key,
      })
    }
  }
  for (const configurator of configurators) {
    if (configurator.id === 'lid' || configurator.id === 'center' || configurator.slots.length === 0) continue
    choices.push({
      title: configurator.title,
      hint: configurator.description ?? '',
      configurator,
      slot: configurator.slots[0].key,
    })
  }
  return choices
}

function pictureOf(option: ConfigOption | undefined, dark: boolean) {
  if (!option) return undefined
  return (dark && option.imageDark) || option.image
}

type TrailStep = { title: string; hint: string; choice?: number }

/** The short name that fits in a progress segment: "Front slot" is "Front". */
function segmentName(title: string) {
  return title.replace(/ slot$| adapter$/, '')
}

/**
 * One progress bar for either route. Each segment is a step; hovering it shows the picture of what is chosen there.
 * The download step sits apart from that bar as its own white pill.
 */
function StepProgress({
  trail,
  index,
  choices,
  config,
  lid,
  custom,
  onGo,
}: {
  trail: TrailStep[]
  index: number
  choices: Choice[]
  config: BuildConfig
  lid: Configurator | undefined
  custom: boolean
  onGo: (index: number) => void
}) {
  const { resolved } = useTheme()
  const dark = resolved === 'dark'
  const last = trail.length - 1
  const buildLast = Math.max(0, last - 1)
  const segment = (item: TrailStep, i: number) => {
          const picked = item.choice !== undefined ? choices[item.choice] : undefined
          const option = picked ? picked.configurator.options.find((o) => o.id === config[picked.slot]) : undefined
          const image = pictureOf(option, dark)
          const lidShots =
            i === 0 && lid
              ? LID_ORDER.flatMap((key) => {
                  const src = pictureOf(
                    lid.options.find((o) => o.id === config[key]),
                    dark,
                  )
                  return src ? [{ key, src }] : []
                })
              : []
          const selection = i === 0 ? (custom ? 'Custom' : 'Recommended') : (option?.name ?? (i === last ? 'Print files' : ''))
          const download = i === last
          const fill = download
            ? 'bg-white text-neutral-950 hover:bg-neutral-100'
            : i === index
              ? 'bg-neon text-white'
              : i < index
                ? 'bg-neon/70 text-white hover:bg-neon/85'
                : 'bg-muted text-muted-foreground hover:bg-foreground/10 hover:text-foreground'
          const shape = download
            ? 'w-auto rounded-full px-3'
            : `w-full px-2 ${
                i === 0 && i === buildLast ? 'rounded-full' : i === 0 ? 'rounded-l-full' : i === buildLast ? 'rounded-r-full' : ''
              }`
          return (
            <li key={`${item.title}-${item.choice ?? 'x'}`} className={`group relative min-w-0 ${download ? 'shrink-0' : 'flex-1'}`}>
              <span className="absolute -top-4 right-0 left-0 h-4" aria-hidden />
              <button
                type="button"
                onClick={() => onGo(i)}
                aria-current={i === index ? 'step' : undefined}
                aria-label={`Step ${i + 1}, ${item.title}${selection ? `, ${selection}` : ''}`}
                className={`flex h-6 items-center justify-center text-[11px] font-medium transition sm:text-xs ${shape} ${fill}`}
              >
                <span className="truncate">{segmentName(item.title)}</span>
              </button>
              <span
                aria-hidden
                className="pointer-events-none absolute bottom-[calc(100%+0.65rem)] left-1/2 z-20 size-2.5 -translate-x-1/2 translate-y-1/2 rotate-45 border-r border-b border-border bg-card opacity-0 transition group-hover:opacity-100 group-has-[:focus-visible]:opacity-100"
              />
              <div
                aria-hidden
                className={`pointer-events-none absolute bottom-[calc(100%+0.65rem)] z-30 min-w-full opacity-0 transition group-hover:opacity-100 group-has-[:focus-visible]:opacity-100 ${
                  i === 0 ? 'left-0' : i === last ? 'right-0' : 'left-1/2 -translate-x-1/2'
                }`}
              >
                <div className="w-max min-w-full max-w-56 rounded-xl border border-border bg-card p-2 shadow-xl">
                  {lidShots.length > 0 ? (
                    <div className="grid grid-cols-4 gap-1">
                      {lidShots.map((shot) => (
                        <img key={shot.key} src={shot.src} alt="" className="size-12 rounded-md bg-picture object-cover" />
                      ))}
                    </div>
                  ) : (
                    image && <img src={image} alt="" className="aspect-square w-36 rounded-lg bg-picture object-cover" />
                  )}
                  <p className={`px-0.5 text-center text-xs font-medium ${image || lidShots.length ? 'mt-1.5' : ''}`}>{item.title}</p>
                  {selection && <p className="px-0.5 text-center text-xs text-muted-foreground">{selection}</p>}
                </div>
              </div>
            </li>
          )
  }
  return (
    <nav className="mb-4 flex items-center gap-3" aria-label="Steps">
      <p className="w-9 shrink-0 text-right text-sm font-medium tabular-nums tracking-tight" aria-label={`Step ${index + 1} of ${trail.length}`}>
        {index + 1}
        <span className="text-muted-foreground">/{trail.length}</span>
      </p>
      <div className="flex min-w-0 flex-1 items-center gap-1.5">
        <ol className="flex h-6 min-w-0 flex-1 gap-px rounded-full ring-1 ring-neon">{trail.slice(0, -1).map(segment)}</ol>
        <ol className="flex h-6 shrink-0">{segment(trail[last], last)}</ol>
      </div>
    </nav>
  )
}

/**
 * The configuration guide as a wizard: one choice at a time, then a summary of the build and its print files.
 * The step lives in the address as `?step=`, beside the choice parameters.
 */
export function ConfigWizard({
  configurators,
  prints,
  guide,
}: {
  configurators: Configurator[]
  prints: PrintFile[]
  guide: Guide
}) {
  const lid = configurators.find((c) => c.id === 'lid')
  const battery = configurators.find((c) => c.id === 'battery')
  const bayonet = configurators.find((c) => c.id === 'bayonet')
  const center = configurators.find((c) => c.id === 'center')
  const centerState = useBuildConfig(center)
  const lidState = useBuildConfig(lid)
  const batteryState = useBuildConfig(battery)
  const bayonetState = useBuildConfig(bayonet)
  const stateOf = (configurator: Configurator) =>
    configurator.id === 'center'
      ? centerState
      : configurator.id === 'battery'
        ? batteryState
        : configurator.id === 'bayonet'
          ? bayonetState
          : lidState

  const choices = choicesOf(configurators)
  const [params, setParams] = useSearchParams()
  const config: BuildConfig = { ...centerState.config, ...lidState.config, ...batteryState.config, ...bayonetState.config }
  // Slot steps stay hidden until the reader picks a custom lid; the recommended layout is the default.
  const recommended = Object.fromEntries((lid?.slots ?? []).map((s) => [s.key, s.default ?? OPEN])) as BuildConfig
  const matchesRecommended = lid ? lid.slots.every((s) => config[s.key] === recommended[s.key]) : true
  const custom = params.get('lid-setup') === 'custom' || (Boolean(lid) && !matchesRecommended && params.get('lid-setup') !== 'recommended')
  const trail: { title: string; hint: string; choice?: number }[] = [
    { title: 'Lid', hint: 'Use the recommended inserts, or choose each slot yourself.' },
    ...choices
      .map((choice, i) => ({ title: choice.title, hint: choice.hint, choice: i }))
      .filter((step) => custom || choices[step.choice].configurator.id !== 'lid'),
    { title: 'Downloads', hint: '' },
  ]
  const raw = Number(params.get('step'))
  const index = Number.isInteger(raw) && raw >= 1 && raw <= trail.length ? raw - 1 : 0
  const go = (next: number) => {
    const i = Math.min(trail.length - 1, Math.max(0, next))
    setParams(
      (prev) => {
        const out = new URLSearchParams(prev)
        if (i === 0) out.delete('step')
        else out.set('step', String(i + 1))
        return out
      },
      { replace: true, preventScrollReset: true },
    )
  }
  const setCustom = (value: boolean) => {
    setParams(
      (prev) => {
        const out = new URLSearchParams(prev)
        if (value) out.set('lid-setup', 'custom')
        else {
          out.delete('lid-setup')
          out.set('lid-setup', 'recommended')
        }
        return out
      },
      { replace: true, preventScrollReset: true },
    )
  }
  const editChoice = (choiceIndex: number) => {
    const item = choices[choiceIndex]
    if (item?.configurator.id === 'lid' && !custom) setCustom(true)
    const at = trail.findIndex((step) => step.choice === choiceIndex)
    // Slot steps are missing from the trail until custom is on; go() in the next paint after setCustom.
    if (at >= 0) go(at)
    else {
      setParams(
        (prev) => {
          const out = new URLSearchParams(prev)
          out.set('lid-setup', 'custom')
          out.set('step', String(choiceIndex + 2))
          return out
        },
        { replace: true, preventScrollReset: true },
      )
    }
  }

  const step = trail[index]
  const choice = step?.choice !== undefined ? choices[step.choice] : undefined
  const summary = index === trail.length - 1
  const onSetup = index === 0 && !summary
  const resetAll = useResetAll(configurators)
  // The address always carries the whole build, so copying it shares it.
  useSyncConfig(configurators)
  const changed = custom || configurators.some((c) => c.slots.some((s) => config[s.key] !== (s.default ?? OPEN)))
  // Recommended means those inserts. A choice that only flipped the flag would leave the lid empty.
  useEffect(() => {
    if (!lid || custom || matchesRecommended) return
    lidState.apply(recommended, (params) => params.set('lid-setup', 'recommended'))
  }, [lid, custom, matchesRecommended, lidState.apply, recommended])

  return (
    <div>
      <div className={onSetup ? 'invisible' : undefined} aria-hidden={onSetup || undefined} inert={onSetup}>
        <StepProgress trail={trail} index={index} choices={choices} config={config} lid={lid} custom={custom} onGo={go} />
      </div>

      <section className={`panel overflow-hidden ${summary ? 'hidden' : ''}`} aria-label={step?.title ?? 'Preview'}>
        <div className="grid lg:grid-cols-[minmax(0,7fr)_minmax(0,5fr)]">
          {/* The preview is as tall as the longest option list, so it keeps one size from step to step. */}
          <div className="relative aspect-[4/3] border-b border-border lg:aspect-auto lg:min-h-[28rem] lg:border-r lg:border-b-0">
            <div className="absolute inset-0">
              {configurators.some((c) => c.model) && (
                <Suspense
                  fallback={
                    <div className="flex size-full items-center justify-center bg-picture">
                      <PreviewSpinner />
                    </div>
                  }
                >
                  <LidPreview
                    configurators={configurators}
                    config={config}
                    focus={
                      choice
                        ? { configurator: choice.configurator.id, slot: choice.slot }
                        : lid
                          ? { configurator: 'lid', slot: 'lid-front' }
                          : undefined
                    }
                    spin={onSetup}
                    markFocused={!onSetup}
                    onSelect={(slot) => {
                      const target = choices.findIndex((c) => c.configurator === lid && c.slot === slot)
                      if (target >= 0) editChoice(target)
                    }}
                  />
                </Suspense>
              )}
            </div>
          </div>
          {/* Every step's list shares one cell; the hidden ones only set the height. */}
          <div className="grid">
            {lid && (
              <div
                className={`col-start-1 row-start-1 ${onSetup ? '' : 'invisible'}`}
                aria-hidden={onSetup ? undefined : true}
                inert={!onSetup}
              >
                <LidSetup
                  lid={lid}
                  config={config}
                  custom={custom}
                  onRecommended={() => {
                    // The flag and the inserts have to land together, or the later address update keeps the empty lid.
                    lidState.apply(recommended, (params) => params.set('lid-setup', 'recommended'))
                  }}
                  onCustom={() => {
                    // A custom lid starts empty. The address flag has to land in the same update as the slots.
                    lidState.apply(
                      Object.fromEntries(lid.slots.map((slot) => [slot.key, OPEN])),
                      (params) => params.set('lid-setup', 'custom'),
                    )
                  }}
                />
              </div>
            )}
            {choices.map((item) => {
              const state = stateOf(item.configurator)
              const current = choice === item
              return (
                <div
                  key={item.title}
                  className={`col-start-1 row-start-1 ${current ? '' : 'invisible'}`}
                  aria-hidden={current ? undefined : true}
                  inert={!current}
                >
                  <OptionList choice={item} config={state.config} onChoose={state.choose} />
                </div>
              )
            })}
          </div>
        </div>
      </section>
      {summary && (
        <Summary choices={choices} config={config} onEdit={editChoice} prints={prints} configurators={configurators} guide={guide} />
      )}

      <div className="mt-4 flex items-center justify-between gap-2">
        <button type="button" className="btn" disabled={index === 0} onClick={() => go(index - 1)}>
          <ChevronLeft className="size-4" /> Back
        </button>
        <button type="button" className="btn" disabled={!changed} onClick={resetAll}>
          <RotateCcw className="size-4" /> Reset all choices
        </button>
        {index < trail.length - 1 && (
          <button type="button" className="btn btn-primary" onClick={() => go(index + 1)}>
            Next <ChevronRight className="size-4" />
          </button>
        )}
      </div>
    </div>
  )
}

/** The first step: the recommended lid, or a custom choice per slot. */
function LidSetup({
  lid,
  config,
  custom,
  onRecommended,
  onCustom,
}: {
  lid: Configurator
  config: BuildConfig
  custom: boolean
  onRecommended: () => void
  onCustom: () => void
}) {
  const { resolved } = useTheme()
  const [pending, setPending] = useState(false)
  const slotName = (key: string) => lid.slots.find((s) => s.key === key)?.name.toLowerCase() ?? key
  const optionName = (id: string) => lid.options.find((o) => o.id === id)?.name ?? id
  const recommended = Object.fromEntries(lid.slots.map((s) => [s.key, s.default ?? OPEN])) as BuildConfig
  const changes = lid.slots
    .filter((s) => config[s.key] !== recommended[s.key] && config[s.key] !== OPEN)
    .map((s) => `The ${optionName(config[s.key])} is removed from the ${slotName(s.key)} slot.`)
  const pickRecommended = () => {
    if (changes.length > 0) setPending(true)
    else onRecommended()
  }
  const line = [
    ...LID_ORDER.map((key) => {
      const slot = lid.slots.find((s) => s.key === key)
      const option = lid.options.find((o) => o.id === recommended[key])
      return slot && option ? `${option.name} in the ${slot.name.toLowerCase()} slot` : ''
    }),
    'a blank insert in the middle',
  ]
    .filter(Boolean)
    .join(', ')
    .replace(/, ([^,]+)$/, ' and $1')

  return (
    <div className="flex flex-col gap-4 p-5 sm:p-6">
      <div>
        <h2 className="text-xl font-semibold">Lid</h2>
        <p className="mt-1 text-sm leading-relaxed text-muted-foreground">
          Use the recommended inserts, or choose each slot yourself.
        </p>
      </div>
      <div role="radiogroup" aria-label="Lid" className="flex flex-col gap-2">
        <button
          type="button"
          role="radio"
          aria-checked={!custom}
          onClick={() => custom && pickRecommended()}
          className={`flex flex-col gap-3 rounded-xl border p-3 text-left transition ${
            !custom ? 'border-neon bg-neon/10' : 'border-border hover:border-neon/40'
          }`}
        >
          <span className="block font-medium">Recommended</span>
          <span className="flex flex-wrap gap-2">
            {LID_ORDER.map((key) => {
              const option = lid.options.find((o) => o.id === recommended[key])
              const src = pictureOf(option, resolved === 'dark')
              return src ? (
                <img key={key} src={src} alt={option?.name ?? ''} className="size-16 rounded-lg bg-picture object-cover" />
              ) : (
                <span key={key} className="size-16 rounded-lg bg-picture" />
              )
            })}
          </span>
          <span className="text-sm leading-snug text-muted-foreground">{line.charAt(0).toUpperCase() + line.slice(1)}.</span>
        </button>
        <button
          type="button"
          role="radio"
          aria-checked={custom}
          onClick={() => !custom && onCustom()}
          className={`rounded-xl border p-3 text-left transition ${
            custom ? 'border-neon bg-neon/10' : 'border-border hover:border-neon/40'
          }`}
        >
          <span className="block font-medium">Custom setup</span>
          <span className="mt-0.5 block text-sm leading-snug text-muted-foreground">
            The front, left, right and back slots start open. Choose an insert for each one.
          </span>
        </button>
      </div>
      {pending && (
        <ConfirmChoice
          title="Use the recommended lid?"
          changes={changes}
          onConfirm={() => {
            setPending(false)
            onRecommended()
          }}
          onCancel={() => setPending(false)}
        />
      )}
    </div>
  )
}

function OptionList({
  choice,
  config,
  onChoose,
}: {
  choice: Choice
  config: BuildConfig
  onChoose: (slot: string, option: string) => void
}) {
  const { resolved } = useTheme()
  const { configurator, slot } = choice
  // Index of the option shown in the info window, if it is open.
  const [info, setInfo] = useState<number | null>(null)
  // A choice that would take an insert out of another slot, waiting for confirmation.
  const [pending, setPending] = useState<string | null>(null)
  const slotName = (key: string) => configurator.slots.find((s) => s.key === key)?.name.toLowerCase() ?? key
  const optionName = (id: string) => configurator.options.find((o) => o.id === id)?.name ?? id
  const partner = configurator.pairs.find((p) => p.slots.includes(slot))?.slots.find((s) => s !== slot)
  const options = configurator.options.filter((o) => allowedIn(configurator, o.id, slot))
  const requestChoose = (option: string) => {
    if (config[slot] === option) return
    if (sideEffects(configurator, config, slot, option).length > 0) setPending(option)
    else onChoose(slot, option)
  }
  const effects = pending ? sideEffects(configurator, config, slot, pending) : []
  const changes = effects.map((effect) => {
    const from = optionName(effect.from)
    const place = `${slotName(effect.slot)} slot`
    if (effect.from === OPEN) return `The ${place} gets the ${optionName(effect.to)}.`
    if (effect.to === OPEN) return `The ${from} is removed from the ${place}.`
    return `The ${place} changes from ${from} to ${optionName(effect.to)}.`
  })

  return (
    <div className="flex flex-col gap-4 p-5 sm:p-6">
      <div>
        <h2 className="text-xl font-semibold">{choice.title}</h2>
        <p className="mt-1 text-sm leading-relaxed text-muted-foreground">{choice.hint}</p>
      </div>
      <div role="radiogroup" aria-label={choice.title} className="flex flex-col gap-2">
        {options.map((option) => {
          const active = config[slot] === option.id
          const elsewhere = option.pair
            ? configurator.pairs
                .filter((p) => !p.slots.includes(slot) && p.slots.every((key) => config[key] === option.id))
                .flatMap((p) => p.slots)
            : option.repeat || option.id === OPEN
              ? []
              : configurator.slots.filter((s) => s.key !== slot && config[s.key] === option.id).map((s) => s.key)
          const where = elsewhere.map(slotName)
          const replaced = displacedGrip(configurator, config, option.id)
          const withPartner = Boolean(option.pair && active && partner && config[partner] === option.id)
          const src = pictureOf(option, resolved === 'dark')
          return (
            <div key={option.id} className="relative">
              <button
                type="button"
                role="radio"
                aria-checked={active}
                onClick={() => !active && requestChoose(option.id)}
                className={`flex w-full items-center gap-3 rounded-xl border p-2 pr-11 text-left transition ${
                  active ? 'border-neon bg-neon/10' : 'border-border hover:border-neon/40'
                }`}
              >
                {src ? (
                  <img src={src} alt="" className="size-20 shrink-0 rounded-lg bg-picture object-cover" />
                ) : (
                  <span className="size-20 shrink-0 rounded-lg bg-picture" />
                )}
                <span className="min-w-0">
                  <span className="block font-medium">{option.name}</span>
                  {option.description && (
                    <span className="mt-0.5 block text-sm leading-snug text-muted-foreground">{option.description}</span>
                  )}
                  {withPartner && (
                    <span className="mt-1 block text-xs text-neon">Fills this slot together with the {slotName(partner!)} slot.</span>
                  )}
                  {replaced && (
                    <span className="mt-1 block text-xs text-neon">Replaces the {replaced.name.toLowerCase()}.</span>
                  )}
                  {where.length > 0 && (
                    <span className="mt-1 block text-xs text-neon">
                      Moves from the {where.join(' and ')} {where.length > 1 ? 'slots' : 'slot'}.
                    </span>
                  )}
                </span>
              </button>
              <button
                type="button"
                onClick={() => setInfo(options.indexOf(option))}
                aria-label={`About ${option.name}`}
                title={`About ${option.name}`}
                className="btn-icon absolute top-2 right-2"
              >
                <Info className="size-4" />
              </button>
            </div>
          )
        })}
      </div>
      {info !== null && (
        <OptionInfo
          title={choice.title}
          options={options}
          index={info}
          chosen={config[slot]}
          onGo={setInfo}
          onChoose={requestChoose}
          onClose={() => setInfo(null)}
        />
      )}
      {pending && (
        <ConfirmChoice
          title={`Choose ${optionName(pending)}?`}
          changes={changes}
          onConfirm={() => {
            onChoose(slot, pending)
            setPending(null)
          }}
          onCancel={() => setPending(null)}
        />
      )}
    </div>
  )
}

/** The finished picture of an option, in the theme's colours. */
function OptionPicture({ option }: { option: ConfigOption | undefined }) {
  const { resolved } = useTheme()
  const src = pictureOf(option, resolved === 'dark')
  return src ? (
    <img src={src} alt={option?.name ?? ''} className="size-full bg-picture object-cover" />
  ) : (
    <span className="block size-full bg-picture" />
  )
}

function Summary({
  choices,
  config,
  onEdit,
  prints,
  configurators,
  guide,
}: {
  choices: Choice[]
  config: BuildConfig
  onEdit: (index: number) => void
  prints: PrintFile[]
  configurators: Configurator[]
  guide: Guide
}) {
  // Three pictures of the build: the lid with its middle insert, the battery adapter and the bayonet adapter.
  const groups: {
    id: string
    title: string
    focus: { configurator: string; slot?: string }
    items: { choice: Choice; index: number }[]
  }[] = []
  choices.forEach((choice, index) => {
    const id = choice.configurator.id === 'center' ? 'lid' : choice.configurator.id
    let group = groups.find((g) => g.id === id)
    if (!group) {
      group = {
        id,
        title: id === 'lid' ? 'Lid' : choice.configurator.title,
        // The lid is seen from the front with all four slots in view; the others from their own viewpoint.
        focus: id === 'lid' ? { configurator: 'lid', slot: choice.slot } : { configurator: id },
        items: [],
      }
      groups.push(group)
    }
    group.items.push({ choice, index })
  })
  return (
    <div className="flex flex-col gap-6">
      <section aria-label="Your choices">
        <h2 className="mb-3 text-xl font-semibold">Your choices</h2>
        <ul className="grid gap-4 md:grid-cols-3">
          {groups.map((group) => (
            <li key={group.id} className="panel flex flex-col overflow-hidden">
              <div className="relative aspect-square border-b border-border">
                <div className="absolute inset-0">
                  {group.id !== 'lid' ? (
                    // One choice, one finished picture: nothing to load.
                    <OptionPicture option={group.items[0].choice.configurator.options.find((o) => o.id === config[group.items[0].choice.slot])} />
                  ) : (
                    configurators.some((c) => c.model) && (
                      <Suspense
                        fallback={
                          <div className="flex size-full items-center justify-center bg-picture">
                            <PreviewSpinner />
                          </div>
                        }
                      >
                        <LidPreview
                          configurators={configurators}
                          config={config}
                          focus={group.focus}
                          markFocused={false}
                          onSelect={(slot) => {
                            const target = choices.findIndex((c) => c.configurator.id === 'lid' && c.slot === slot)
                            if (target >= 0) onEdit(target)
                          }}
                        />
                      </Suspense>
                    )
                  )}
                </div>
              </div>
              <div className="flex flex-1 flex-col gap-2 p-4">
                <h3 className="text-sm font-semibold tracking-[0.14em] text-muted-foreground uppercase">{group.title}</h3>
                <ul className="flex flex-col gap-1.5">
                  {group.items.map(({ choice, index }) => {
                    const option = choice.configurator.options.find((o) => o.id === config[choice.slot])
                    return (
                      <li key={choice.slot} className="flex items-center gap-3">
                        <span className="min-w-0 flex-1">
                          {group.items.length > 1 && (
                            <span className="block truncate text-xs text-muted-foreground">{choice.title}</span>
                          )}
                          <span className="block truncate font-medium">{option?.name ?? 'Open'}</span>
                        </span>
                        <button type="button" className="btn h-8 px-2.5 text-xs" onClick={() => onEdit(index)}>
                          <Pencil className="size-3" aria-hidden />
                          Change
                        </button>
                      </li>
                    )
                  })}
                </ul>
              </div>
            </li>
          ))}
        </ul>
      </section>
      <PrintFiles prints={prints} config={config} configurators={configurators} />
      <SeriesNav guide={guide} action="Assemble your Caznic" search={configQuery(configurators, config)} />
    </div>
  )
}
