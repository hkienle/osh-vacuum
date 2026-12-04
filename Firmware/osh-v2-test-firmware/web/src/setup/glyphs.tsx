// Small line glyphs per extension type (24 × 24, stroke = currentColor).
import type { ReactNode } from 'react';

const P = { fill: 'none', stroke: 'currentColor', strokeWidth: 1.6, strokeLinecap: 'round', strokeLinejoin: 'round' } as const;

const screen = (h: number): ReactNode => (
  <><rect x="3" y={12 - h / 2} width="18" height={h} rx="1.5" /><path d={`M6 ${12 - h / 2 + 3}h7`} /><path d={`M6 ${12 - h / 2 + 5.5}h4`} /></>
);

const G: Record<string, ReactNode> = {
  ssd1306_64: screen(11),
  ssd1306_32: screen(7),
  sh1107: screen(16),
  neoslider: <><path d="M3 12h18" /><rect x="10" y="8" width="4" height="8" rx="1" /><circle cx="5" cy="5" r="1" /><circle cx="9.7" cy="5" r="1" /><circle cx="14.3" cy="5" r="1" /><circle cx="19" cy="5" r="1" /></>,
  is31fl3741: <>{[6, 10, 14, 18].flatMap((x) => [7, 12, 17].map((y) => <circle key={`${x}${y}`} cx={x} cy={y} r="1.3" />))}</>,
  sht40: <><path d="M10 4a2 2 0 0 1 4 0v9.5a4 4 0 1 1-4 0z" /><path d="M12 9v7" /><path d="M18.5 5.5c1.2 1.6 1.8 2.6 1.8 3.4a1.8 1.8 0 0 1-3.6 0c0-.8.6-1.8 1.8-3.4z" /></>,
  veml7700: <><circle cx="12" cy="12" r="3.5" /><path d="M12 3v2.5M12 18.5V21M3 12h2.5M18.5 12H21M5.6 5.6l1.8 1.8M16.6 16.6l1.8 1.8M5.6 18.4l1.8-1.8M16.6 7.4l1.8-1.8" /></>,
  mpr121: <><path d="M9 11V5.5a1.5 1.5 0 0 1 3 0V11" /><path d="M12 10.5V9a1.5 1.5 0 0 1 3 0v2M15 10.5a1.5 1.5 0 0 1 3 0V15a6 6 0 0 1-6 6h-.5a5 5 0 0 1-4-2l-2.8-3.8a1.5 1.5 0 0 1 2.3-1.9L9 15" /></>,
  vl6180x: <><rect x="3" y="8" width="5" height="8" rx="1" /><path d="M8 12h11" strokeDasharray="2 2.2" /><path d="M21 5v14" /><path d="m16 9.5 3 2.5-3 2.5" /></>,
  icm20948: <><path d="M12 13V3.5M12 13l-7.5 5M12 13l7.5 5" /><path d="m9.8 5.5 2.2-2 2.2 2" /><circle cx="12" cy="13" r="1.4" /><path d="M6 9.5a7 7 0 0 1 2.5-3.4" /></>,
  st25dv: <><path d="M8 7.5a6.5 6.5 0 0 1 0 9" /><path d="M11.5 5a10 10 0 0 1 0 14" /><path d="M15 3a13 13 0 0 1 0 18" /><circle cx="5" cy="12" r="1.3" /></>,
  encoder: <><circle cx="12" cy="12" r="6.5" /><path d="M12 12V7.5" /><path d="M12 2.5v1.5M12 20v1.5M2.5 12H4M20 12h1.5M5.3 5.3l1 1M17.7 17.7l1 1M5.3 18.7l1-1M17.7 6.3l1-1" /></>,
  pcf8574: <><rect x="6" y="5" width="12" height="14" rx="1.5" /><path d="M3 8h3M3 12h3M3 16h3M18 8h3M18 12h3M18 16h3" /><circle cx="9" cy="8" r=".6" /></>,
  lps33hw: <><path d="M4.5 16a8 8 0 1 1 15 0" /><path d="M12 15l3.5-5" /><circle cx="12" cy="15.5" r="1.3" /><path d="M5 20h14" /></>,
  pca9546: <><path d="M3 12h5" /><path d="M8 12c4 0 4-6.5 8-6.5h5M8 12c4 0 4-2.2 8-2.2h5M8 12c4 0 4 2.2 8 2.2h5M8 12c4 0 4 6.5 8 6.5h5" /></>,
  hub: <><circle cx="12" cy="12" r="2.5" /><path d="M12 9.5V3M12 14.5V21M9.5 12H3M14.5 12H21M13.8 10.2l4-4" /></>,
  breakout: <><rect x="4" y="6" width="16" height="12" rx="1.5" /><path d="M7.5 18v3M10.5 18v3M13.5 18v3M16.5 18v3" /><path d="M8 10h8" /></>,
  booster: <><path d="M4 18h16" /><path d="M8 14l4-8 4 8" /><path d="M12 6v9" /></>,
  led: <>{[5, 9.7, 14.3, 19].map((x) => <circle key={x} cx={x} cy="12" r="1.8" />)}<path d="M3 16.5h18" /></>,
  ntc: <><path d="M10 4a2 2 0 0 1 4 0v9.5a4 4 0 1 1-4 0z" /><path d="M12 10v6" /></>,
  bat: <><rect x="3" y="7" width="16" height="10" rx="2" /><path d="M21 10.5v3" /><path d="M7 12h3M8.5 10.5v3M13 12h3" /></>,
  motor: <><circle cx="12" cy="12" r="7.5" /><circle cx="12" cy="12" r="1.8" /><path d="M12 4.5c2 2.5 2 4.5 0 5.7M19.5 12c-2.5 2-4.5 2-5.7 0M12 19.5c-2-2.5-2-4.5 0-5.7M4.5 12c2.5-2 4.5-2 5.7 0" /></>,
  brush: <><rect x="4" y="5" width="16" height="6" rx="1.5" /><path d="M6.5 11v8M9.5 11v8M12 11v8M14.5 11v8M17.5 11v8" /></>,
  jumper: <><circle cx="6" cy="12" r="1.6" /><circle cx="12" cy="12" r="1.6" /><circle cx="18" cy="12" r="1.6" /><rect x="3.5" y="8.5" width="11" height="7" rx="1.5" /></>,
};

export function Glyph({ k, s = 20 }: { k: string; s?: number }) {
  return <svg width={s} height={s} viewBox="0 0 24 24" {...P} aria-hidden="true">{G[k] ?? <rect x="5" y="5" width="14" height="14" rx="2" />}</svg>;
}

export const IconExt = ({ s = 11 }: { s?: number }) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P} strokeWidth={2} aria-hidden="true"><path d="M14 4h6v6M20 4l-9 9M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5" /></svg>
);
