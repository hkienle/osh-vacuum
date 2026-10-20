import { Info, Lightbulb, TriangleAlert } from 'lucide-react'
import { bulletHex } from '@/lib/colors'
import type { Bullet } from '@/lib/types'

export const BULLET_KINDS = [
  { key: 'step', label: 'Action' },
  { key: 'note', label: 'Note' },
  { key: 'warning', label: 'Caution' },
  { key: 'tip', label: 'Tip' },
] as const

export function BulletMarker({ bullet, size = 'md' }: { bullet: Pick<Bullet, 'kind' | 'color'>; size?: 'sm' | 'md' }) {
  const icon = size === 'sm' ? 'size-4' : 'size-[18px]'
  if (bullet.kind === 'note') return <Info className={`${icon} text-muted-foreground`} aria-label="Note" />
  if (bullet.kind === 'warning')
    return <TriangleAlert className={`${icon} text-amber-500`} aria-label="Caution" />
  if (bullet.kind === 'tip') return <Lightbulb className={`${icon} text-emerald-500`} aria-label="Tip" />
  return (
    <span
      className={`block rounded-full ring-2 ring-background ${size === 'sm' ? 'size-2.5' : 'size-3'}`}
      style={{ backgroundColor: bulletHex(bullet.color) }}
      aria-hidden="true"
    />
  )
}
