import type { BulletColor, MarkColor } from './types'

export const MARK_COLORS: { key: MarkColor; label: string; hex: string }[] = [
  { key: 'red', label: 'Red', hex: '#ef4444' },
  { key: 'orange', label: 'Orange', hex: '#f97316' },
  { key: 'yellow', label: 'Yellow', hex: '#eab308' },
  { key: 'green', label: 'Green', hex: '#22c55e' },
  { key: 'cyan', label: 'Cyan', hex: '#06b6d4' },
  { key: 'blue', label: 'Blue', hex: '#3b82f6' },
  { key: 'violet', label: 'Violet', hex: '#a855f7' },
  { key: 'pink', label: 'Pink', hex: '#ec4899' },
]

const HEX = Object.fromEntries(MARK_COLORS.map((c) => [c.key, c.hex])) as Record<MarkColor, string>

export function markHex(color: MarkColor): string {
  return HEX[color] ?? HEX.red
}

/** Neutral bullets follow the theme foreground, so they work in light and dark mode. */
export function bulletHex(color: BulletColor): string {
  return color === 'neutral' ? 'var(--foreground)' : markHex(color)
}
