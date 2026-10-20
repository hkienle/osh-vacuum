import { useCallback, useEffect, useMemo, useSyncExternalStore } from 'react'
import { useSearchParams } from 'react-router-dom'
import type { BuildConfig, Component, Configurator, Guide, Step } from './types'

export const OPEN = 'open'

const STORE_KEY = 'caznic-build-config'

// Saved choices can change without the address changing (a reset), so readers are told separately.
let revision = 0
const listeners = new Set<() => void>()
const subscribe = (listener: () => void) => {
  listeners.add(listener)
  return () => void listeners.delete(listener)
}
const getRevision = () => revision

function stored(): BuildConfig {
  try {
    const value = JSON.parse(localStorage.getItem(STORE_KEY) ?? '{}')
    return value && typeof value === 'object' ? value : {}
  } catch {
    return {}
  }
}

/** The partner of a slot in a pair, if any. */
function partnerOf(configurator: Configurator, key: string) {
  const pair = configurator.pairs.find((p) => p.slots.includes(key))
  return pair?.slots.find((s) => s !== key)
}

const optionById = (configurator: Configurator, option: string) => configurator.options.find((o) => o.id === option)

const isPair = (configurator: Configurator, option: string) => optionById(configurator, option)?.pair === true

const repeats = (configurator: Configurator, option: string) => optionById(configurator, option)?.repeat === true

const isGrip = (configurator: Configurator, option: string) => optionById(configurator, option)?.grip === true

/** Whether `option` may occupy `slot`. Open can go anywhere. */
export function allowedIn(configurator: Configurator, option: string, slot: string) {
  if (option === OPEN) return true
  const only = optionById(configurator, option)?.only
  return !only || only.includes(slot)
}

/** The other grip already on the lid. Choosing `option` removes it. */
export function displacedGrip(configurator: Configurator, config: BuildConfig, option: string) {
  if (!isGrip(configurator, option)) return undefined
  const id = configurator.slots.map((slot) => config[slot.key]).find((value) => value !== option && isGrip(configurator, value))
  return id ? optionById(configurator, id) : undefined
}

/** A lid has one grip, so every grip except `option` leaves. */
function dropOtherGrips(configurator: Configurator, config: BuildConfig, option: string) {
  if (!isGrip(configurator, option)) return
  for (const key of Object.keys(config)) {
    if (config[key] !== option && isGrip(configurator, config[key])) config[key] = OPEN
  }
}

/** The option a slot has until the reader chooses. */
export const defaultOf = (configurator: Configurator, key: string) =>
  configurator.slots.find((s) => s.key === key)?.default ?? OPEN

/** The configurators of a guide; frozen versions have at most one. */
export const configuratorsOf = (guide: Guide): Configurator[] =>
  guide.configurators ?? (guide.configurator ? [guide.configurator] : [])

/**
 * Address query for a configuration. Every slot is written, defaults too, so a shared link always means
 * exactly this build and never the choices the person opening it saved earlier.
 */
export function configQuery(configurators: Configurator[], config: BuildConfig) {
  const params = new URLSearchParams()
  for (const configurator of configurators) {
    for (const slot of configurator.slots) params.set(slot.key, config[slot.key] ?? defaultOf(configurator, slot.key))
  }
  return params.size ? `?${params}` : ''
}

/** A configurator's choices: from the address if it has any of them (shared links), otherwise from the last visit. */
function readConfig(configurator: Configurator, params: URLSearchParams): BuildConfig {
  // A link with choices is taken as a whole; slots it leaves out have their default.
  const fromLink = configurator.slots.some((s) => params.has(s.key))
  const source: BuildConfig = fromLink ? Object.fromEntries(params) : stored()
  const raw: BuildConfig = {}
  for (const slot of configurator.slots) if (source[slot.key]) raw[slot.key] = source[slot.key]
  return normalize(configurator, raw)
}

/** Every slot with a known option. A repeating option may fill several slots; every other option is in one place, and a paired one fills both slots of a pair. The first grip in slot order stays, and any other grip is removed. */
export function normalize(configurator: Configurator, raw: BuildConfig): BuildConfig {
  const known = new Set(configurator.options.map((o) => o.id))
  const config: BuildConfig = {}
  for (const slot of configurator.slots) {
    const value = raw[slot.key]
    const allowed = value && known.has(value) && allowedIn(configurator, value, slot.key)
    config[slot.key] = allowed ? value : defaultOf(configurator, slot.key)
  }
  let grip: string | undefined
  for (const slot of configurator.slots) {
    const option = config[slot.key]
    if (!isGrip(configurator, option)) continue
    if (!grip) grip = option
    else if (option !== grip) config[slot.key] = OPEN
  }
  const used = new Set<string>()
  for (const pair of configurator.pairs) {
    const [a, b] = pair.slots
    const option = [config[a], config[b]].find((o) => isPair(configurator, o))
    if (!option) continue
    if (used.has(option)) {
      for (const s of pair.slots) if (config[s] === option) config[s] = OPEN
      continue
    }
    used.add(option)
    config[a] = config[b] = option
  }
  for (const slot of configurator.slots) {
    const option = config[slot.key]
    // A paired option in a slot without a partner cannot be built.
    if (isPair(configurator, option) && !partnerOf(configurator, slot.key)) config[slot.key] = OPEN
    else if (option !== OPEN && !isPair(configurator, option) && !repeats(configurator, option)) {
      if (used.has(option)) config[slot.key] = OPEN
      else used.add(option)
    }
  }
  return config
}

/** The places an option can go: each slot, or each pair of slots for a paired option. */
export function placesFor(configurator: Configurator, option: string): { slots: string[]; name: string }[] {
  const name = (key: string) => configurator.slots.find((s) => s.key === key)?.name ?? key
  return isPair(configurator, option)
    ? configurator.pairs.map((p) => ({
        slots: p.slots,
        name: p.slots.map((s, i) => (i ? name(s).toLowerCase() : name(s))).join(' & '),
      }))
    : configurator.slots.filter((s) => allowedIn(configurator, option, s.key)).map((s) => ({ slots: [s.key], name: s.name }))
}

/**
 * Moves an option to a place (null: not used). Options already there move into the slots it left, if they fit;
 * otherwise they are taken out.
 */
export function place(configurator: Configurator, config: BuildConfig, option: string, slots: string[] | null): BuildConfig {
  const next = { ...config }
  const left = configurator.slots.map((s) => s.key).filter((k) => next[k] === option)
  for (const k of left) next[k] = OPEN
  if (!slots) return normalize(configurator, next)
  const displaced = [...new Set(slots.map((k) => next[k]).filter((o) => o !== OPEN))]
  for (const o of displaced) for (const k of Object.keys(next)) if (next[k] === o) next[k] = OPEN
  for (const k of slots) next[k] = option
  const free = left.filter((k) => next[k] === OPEN)
  for (const o of displaced) {
    if (!isPair(configurator, o)) {
      if (free.length) next[free.shift()!] = o
    } else if (configurator.pairs.some((p) => p.slots.length === free.length && p.slots.every((k) => free.includes(k)))) {
      for (const k of free.splice(0)) next[k] = o
    }
  }
  dropOtherGrips(configurator, next, option)
  return normalize(configurator, next)
}

/**
 * Sets the insert in one slot. A repeating insert stays in the other slots. Any other insert leaves the slot
 * it was in. Choosing a paired insert fills the opposite slot as well, and choosing something else in one
 * of its slots takes the pair out of both. Choosing a grip removes any other grip.
 */
export function choose(configurator: Configurator, config: BuildConfig, slotKey: string, option: string): BuildConfig {
  if (config[slotKey] === option) return config
  if (!allowedIn(configurator, option, slotKey)) return config
  const next = { ...config }
  const current = next[slotKey]
  if (isPair(configurator, current)) {
    for (const pair of configurator.pairs) {
      if (!pair.slots.includes(slotKey)) continue
      for (const key of pair.slots) if (next[key] === current) next[key] = OPEN
    }
  }
  if (isPair(configurator, option)) {
    for (const key of Object.keys(next)) if (next[key] === option) next[key] = OPEN
    const pair = configurator.pairs.find((p) => p.slots.includes(slotKey))
    if (pair) for (const key of pair.slots) next[key] = option
  } else {
    if (option !== OPEN && !repeats(configurator, option)) {
      for (const key of Object.keys(next)) if (next[key] === option) next[key] = OPEN
    }
    next[slotKey] = option
  }
  dropOtherGrips(configurator, next, option)
  return normalize(configurator, next)
}

/**
 * Other slots that change because of the choice in `slot`, apart from the chosen insert leaving the slot it
 * was already in. Replacing only the slot being edited, or moving that same insert into it, does not ask.
 */
export function sideEffects(
  configurator: Configurator,
  config: BuildConfig,
  slot: string,
  option: string,
): { slot: string; from: string; to: string }[] {
  const next = choose(configurator, config, slot, option)
  return configurator.slots
    .filter((s) => s.key !== slot && next[s.key] !== config[s.key])
    .filter((s) => !(config[s.key] === option && next[s.key] === OPEN))
    .map((s) => ({ slot: s.key, from: config[s.key], to: next[s.key] }))
}

/** The reader's choices for several configurators at once, e.g. every configurator of a guide. */
export function useBuildConfigs(configurators: Configurator[]) {
  const [params] = useSearchParams()
  const savedRevision = useSyncExternalStore(subscribe, getRevision)
  return useMemo(
    () => Object.assign({}, ...configurators.map((c) => readConfig(c, params))) as BuildConfig,
    [configurators, params, savedRevision],
  )
}

/**
 * Keeps the address and the saved choices in step on a page that follows the configuration. A link with
 * choices is adopted into the saved ones; a page opened without them gets the saved choices in its address,
 * so copying the address shares the build.
 */
export function useSyncConfig(configurators: Configurator[]) {
  const [params, setParams] = useSearchParams()
  const config = useBuildConfigs(configurators)
  const keys = useMemo(() => configurators.flatMap((c) => c.slots.map((s) => s.key)), [configurators])

  useEffect(() => {
    if (keys.length === 0) return
    const linked = keys.some((key) => params.has(key))
    const saved = stored()
    if (linked && keys.some((key) => saved[key] !== config[key])) {
      localStorage.setItem(STORE_KEY, JSON.stringify({ ...saved, ...config }))
      revision++
      for (const listener of listeners) listener()
    }
    if (keys.some((key) => params.get(key) !== config[key])) {
      setParams(
        (prev) => {
          const out = new URLSearchParams(prev)
          for (const key of keys) out.set(key, config[key])
          return out
        },
        { replace: true, preventScrollReset: true },
      )
    }
  }, [keys, params, config, setParams])

  return config
}

/** Puts every slot of every configurator back to its default, in one change of the saved choices and the address. */
export function useResetAll(configurators: Configurator[]) {
  const [, setParams] = useSearchParams()
  return useCallback(() => {
    const defaults: BuildConfig = {}
    for (const configurator of configurators) {
      for (const slot of configurator.slots) defaults[slot.key] = slot.default ?? OPEN
    }
    localStorage.setItem(STORE_KEY, JSON.stringify({ ...stored(), ...defaults }))
    revision++
    for (const listener of listeners) listener()
    setParams(
      (prev) => {
        const out = new URLSearchParams(prev)
        for (const [key, value] of Object.entries(defaults)) out.set(key, value)
        out.delete('lid-setup')
        return out
      },
      { replace: true, preventScrollReset: true },
    )
  }, [configurators, setParams])
}

/** The reader's choices for one configurator, with the actions that change them. */
export function useBuildConfig(configurator: Configurator | undefined) {
  const [params, setParams] = useSearchParams()
  const savedRevision = useSyncExternalStore(subscribe, getRevision)

  const config = useMemo(
    () => (configurator ? readConfig(configurator, params) : {}),
    [configurator, params, savedRevision],
  )

  const update = useCallback(
    (next: BuildConfig) => {
      if (!configurator) return
      localStorage.setItem(STORE_KEY, JSON.stringify({ ...stored(), ...next }))
      revision++
      for (const listener of listeners) listener()
      setParams(
        (prev) => {
          const out = new URLSearchParams(prev)
          for (const slot of configurator.slots) out.set(slot.key, next[slot.key])
          return out
        },
        { replace: true, preventScrollReset: true },
      )
    },
    [configurator, setParams],
  )

  const chooseSlot = useCallback(
    (slot: string, option: string) => configurator && update(choose(configurator, config, slot, option)),
    [configurator, config, update],
  )
  const apply = useCallback(
    (partial: BuildConfig, url?: (params: URLSearchParams) => void) => {
      if (!configurator) return
      const next = normalize(configurator, { ...config, ...partial })
      localStorage.setItem(STORE_KEY, JSON.stringify({ ...stored(), ...next }))
      revision++
      for (const listener of listeners) listener()
      setParams(
        (prev) => {
          const out = new URLSearchParams(prev)
          for (const slot of configurator.slots) out.set(slot.key, next[slot.key])
          url?.(out)
          return out
        },
        { replace: true, preventScrollReset: true },
      )
    },
    [configurator, config, setParams],
  )
  const reset = useCallback(
    () => configurator && update(Object.fromEntries(configurator.slots.map((s) => [s.key, s.default ?? OPEN]))),
    [configurator, update],
  )

  return { config, choose: chooseSlot, apply, reset }
}

export function stepApplies(step: Step, config: BuildConfig) {
  if (!step.when) return true
  return step.when.some((condition) =>
    Object.entries(condition).every(([key, options]) => {
      const value = config[key] ?? OPEN
      return options.includes(value) || (options.includes('*') && value !== OPEN)
    }),
  )
}

/** When a conditional step is shown, in words: "Front slot: LED insert, or right slot: LED insert". */
export function describeCondition(step: Step, configurators: Configurator[]) {
  if (!step.when) return ''
  const describe = (key: string, ids: string[]) => {
    const configurator = configurators.find((c) => c.slots.some((s) => s.key === key))
    const name = configurator?.slots.find((s) => s.key === key)?.name.toLowerCase() ?? key
    const option = (id: string) =>
      id === '*' ? 'any insert' : (configurator?.options.find((o) => o.id === id)?.name ?? (id === OPEN ? 'Open' : id))
    // Several slots are told apart as slots; a single one is named by itself.
    const label = configurator && configurator.slots.length > 1 ? `${name} slot` : name
    return `${label}: ${ids.map(option).join(' or ')}`
  }
  const text = step.when
    .map((condition) =>
      Object.entries(condition)
        .map(([key, ids]) => describe(key, ids))
        .join(' and '),
    )
    .join(', or ')
  return text.charAt(0).toUpperCase() + text.slice(1)
}

/** The steps and parts of a guide for one configuration. Components only count the steps shown for every configuration. */
export function configureGuide(guide: Guide, config: BuildConfig): { steps: Step[]; components: Component[] } {
  if (configuratorsOf(guide).length === 0) return { steps: guide.steps, components: guide.components }
  const steps = guide.steps.filter((s) => stepApplies(s, config))
  const extra = new Map<string, number>()
  for (const step of steps) {
    if (!step.when) continue
    for (const p of step.parts) extra.set(p.componentId, (extra.get(p.componentId) ?? 0) + p.quantity)
  }
  const components = guide.components
    .map((c) => (c.kind === 'part' ? { ...c, quantity: c.quantity + (extra.get(c.id) ?? 0) } : c))
    .filter((c) => c.kind === 'tool' || c.quantity > 0)
  return { steps, components }
}
