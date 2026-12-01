import { useMemo } from 'react';
import { ledDimOpacity, ledOnOpacity, ledThemeColor, ledsOnFromPercent } from '@/lib/ledBar';
import { cn } from '@/lib/utils';

interface LedBarPreviewProps {
  percent: number;
  theme?: number;
  dimPercent?: number;
  onPercent?: number;
  /** When true, lit segments fill from the opposite end (matches led_rev). */
  reversed?: boolean;
  className?: string;
}

export function LedBarPreview({
  percent,
  theme = 1,
  dimPercent = 0,
  onPercent = 100,
  reversed = false,
  className,
}: LedBarPreviewProps) {
  const litCount = ledsOnFromPercent(percent);
  const onColor = ledThemeColor(theme);
  const dimAlpha = ledDimOpacity(dimPercent);
  const onAlpha = ledOnOpacity(onPercent);

  const segments = useMemo(() => {
    const fromLeft = Array.from({ length: 5 }, (_, i) => i < litCount);
    return reversed ? [...fromLeft].reverse() : fromLeft;
  }, [litCount, reversed]);

  return (
    <div className={cn('flex items-center gap-1.5', className)} aria-hidden="true">
      {segments.map((lit, index) => (
        <span
          key={index}
          className="h-2.5 w-5 rounded-sm border border-border/60"
          style={{
            backgroundColor: lit
              ? onColor === 'transparent'
                ? `rgba(255,255,255,${onAlpha})`
                : `color-mix(in srgb, ${onColor} ${Math.round(onAlpha * 100)}%, transparent)`
              : onColor === 'transparent'
                ? `rgba(255,255,255,${dimAlpha || 0.15})`
                : `color-mix(in srgb, ${onColor} ${Math.round((dimAlpha || 0.15) * 100)}%, transparent)`,
            boxShadow: lit ? `0 0 6px ${onColor === 'transparent' ? 'rgba(255,255,255,0.4)' : onColor}` : undefined,
          }}
        />
      ))}
    </div>
  );
}
