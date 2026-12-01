/** Match Firmware/src/led/led.cpp ledsOnFromPercent(). */
export function ledsOnFromPercent(percent: number): number {
  const p = Math.max(0, Math.min(100, Math.round(percent)));
  if (p === 0) return 0;
  if (p <= 25) return 1;
  if (p <= 50) return 2;
  if (p <= 75) return 3;
  if (p < 98) return 4;
  return 5;
}

/** Match Firmware LedTheme accent colors (barThemeForeground). */
export function ledThemeColor(theme: number): string {
  switch (theme) {
    case 0:
      return 'transparent';
    case 2:
      return '#0000ff';
    case 3:
      return '#00ff00';
    case 4:
      return '#ff1493';
    case 5:
      return '#ff8c00';
    case 6:
      return '#ffff00';
    case 1:
    default:
      return '#ffffff';
  }
}

export function ledDimOpacity(dimPercent: number): number {
  const d = Math.max(0, Math.min(50, Math.round(dimPercent)));
  if (d === 0) return 0;
  return d / 100;
}

export function ledOnOpacity(onPercent: number): number {
  const p = Math.max(10, Math.min(100, Math.round(onPercent)));
  return p / 100;
}
