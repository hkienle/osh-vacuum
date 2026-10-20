import { Clock, Gauge, ListOrdered } from 'lucide-react'
import type { Difficulty } from '@/lib/types'

export const DIFFICULTY_LABEL: Record<Difficulty, string> = {
  easy: 'Easy',
  moderate: 'Moderate',
  difficult: 'Difficult',
}

const DIFFICULTY_TONE: Record<Difficulty, string> = {
  easy: 'text-emerald-600 dark:text-emerald-400',
  moderate: 'text-amber-600 dark:text-amber-400',
  difficult: 'text-red-600 dark:text-red-400',
}

export function GuideMeta({
  difficulty,
  duration,
  stepCount,
}: {
  difficulty: Difficulty
  duration: string
  stepCount: number
}) {
  return (
    <div className="flex flex-wrap items-center gap-x-5 gap-y-2 text-sm text-muted-foreground">
      <span className="inline-flex items-center gap-1.5">
        <Gauge className={`size-4 ${DIFFICULTY_TONE[difficulty]}`} />
        <span className={DIFFICULTY_TONE[difficulty]}>{DIFFICULTY_LABEL[difficulty]}</span>
      </span>
      {stepCount > 0 && (
        <span className="inline-flex items-center gap-1.5">
          <ListOrdered className="size-4" />
          {stepCount} {stepCount === 1 ? 'step' : 'steps'}
        </span>
      )}
      {duration && (
        <span className="inline-flex items-center gap-1.5">
          <Clock className="size-4" />
          {duration}
        </span>
      )}
    </div>
  )
}
