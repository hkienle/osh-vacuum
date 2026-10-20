import { ArrowDown, ArrowUp, Package, Plus, Trash, Wrench } from 'lucide-react'
import { uid } from '@/lib/id'
import type { Component, Guide } from '@/lib/types'

interface Props {
  guide: Guide
  onUpdate: (update: (g: Guide) => Guide, coalesce?: string) => void
}

export function ComponentsEditor({ guide, onUpdate }: Props) {
  const usage = new Map<string, number>()
  guide.steps.forEach((s) => s.parts.forEach((p) => usage.set(p.componentId, (usage.get(p.componentId) ?? 0) + 1)))

  const setComponents = (fn: (list: Component[]) => Component[], coalesce?: string) =>
    onUpdate((g) => ({ ...g, components: fn(g.components) }), coalesce)

  const set = (id: string, patch: Partial<Component>, coalesce?: string) =>
    setComponents((list) => list.map((c) => (c.id === id ? { ...c, ...patch } : c)), coalesce)

  const add = (kind: Component['kind']) =>
    setComponents((list) => [...list, { id: uid(), kind, name: '', quantity: 1, note: '' }])

  const remove = (c: Component) => {
    const used = usage.get(c.id)
    if (used && !confirm(`“${c.name || 'This item'}” is used in ${used} step(s). Remove it everywhere?`)) return
    onUpdate((g) => ({
      ...g,
      components: g.components.filter((x) => x.id !== c.id),
      steps: g.steps.map((s) => ({ ...s, parts: s.parts.filter((p) => p.componentId !== c.id) })),
    }))
  }

  const move = (id: string, dir: -1 | 1) =>
    setComponents((list) => {
      const i = list.findIndex((c) => c.id === id)
      const j = i + dir
      if (j < 0 || j >= list.length) return list
      const next = [...list]
      ;[next[i], next[j]] = [next[j], next[i]]
      return next
    })

  const section = (kind: Component['kind']) => {
    const items = guide.components.filter((c) => c.kind === kind)
    const Icon = kind === 'part' ? Package : Wrench
    return (
      <section className="panel p-5">
        <div className="mb-4 flex items-center justify-between">
          <h3 className="flex items-center gap-2 font-semibold">
            <Icon className="size-4" /> {kind === 'part' ? 'Parts' : 'Tools'}
          </h3>
          <button className="btn h-8 text-xs" onClick={() => add(kind)}>
            <Plus className="size-3.5" /> Add {kind}
          </button>
        </div>
        {items.length === 0 && (
          <p className="rounded-lg border border-dashed border-border p-4 text-center text-sm text-muted-foreground">
            {kind === 'part'
              ? 'List every part needed, e.g. “M3×8 screw”, with the total quantity.'
              : 'List the tools needed, e.g. “Hex key 2.5 mm”.'}
          </p>
        )}
        <div className="flex flex-col gap-2">
          {items.map((c, i) => (
            <div key={c.id} className="group flex flex-wrap items-center gap-2 sm:flex-nowrap">
              {kind === 'part' && (
                <input
                  type="number"
                  min={1}
                  className="input w-20 text-right"
                  value={c.quantity}
                  onChange={(e) => set(c.id, { quantity: Math.max(1, Number(e.target.value) || 1) }, `qty-${c.id}`)}
                  aria-label="Quantity"
                />
              )}
              <input
                className="input min-w-40 flex-[2]"
                placeholder={kind === 'part' ? 'Part name' : 'Tool name'}
                value={c.name}
                onChange={(e) => set(c.id, { name: e.target.value }, `name-${c.id}`)}
              />
              <input
                className="input min-w-40 flex-[3]"
                placeholder="Note (optional), e.g. printed in PETG"
                value={c.note}
                onChange={(e) => set(c.id, { note: e.target.value }, `note-${c.id}`)}
              />
              <div className="flex shrink-0 items-center">
                <span className="w-16 text-right text-xs text-muted-foreground tabular-nums">
                  {usage.get(c.id) ? `${usage.get(c.id)} step${usage.get(c.id) === 1 ? '' : 's'}` : 'unused'}
                </span>
                <button className="btn-icon" disabled={i === 0} onClick={() => move(c.id, -1)} title="Move up">
                  <ArrowUp className="size-4" />
                </button>
                <button className="btn-icon" disabled={i === items.length - 1} onClick={() => move(c.id, 1)} title="Move down">
                  <ArrowDown className="size-4" />
                </button>
                <button className="btn-icon hover:text-red-500" onClick={() => remove(c)} title="Remove">
                  <Trash className="size-4" />
                </button>
              </div>
            </div>
          ))}
        </div>
      </section>
    )
  }

  return (
    <div className="flex flex-col gap-6">
      <div>
        <h2 className="text-xl font-semibold">Parts & tools</h2>
        <p className="text-sm text-muted-foreground">
          Shown in the “What you need” section. Tick them in each step to list them alongside the instructions.
        </p>
      </div>
      {section('part')}
      {section('tool')}
    </div>
  )
}
