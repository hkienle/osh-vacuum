// Small inline icons (stroke = currentColor).
const P = { fill: 'none', stroke: 'currentColor', strokeWidth: 1.7, strokeLinecap: 'round', strokeLinejoin: 'round' } as const;

type I = { s?: number };

export const IconUsb = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}>
    <path d="M12 2.5v15" /><path d="M9.2 5.3 12 2.5l2.8 2.8" /><circle cx="12" cy="19.5" r="2" />
    <path d="M12 14l-5-3V8.2" /><rect x="5.6" y="5.8" width="2.8" height="2.4" /><path d="M12 12l5-3V7" /><circle cx="17" cy="6" r="1.3" />
  </svg>
);
export const IconBle = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M7 7l10 10-5 4V3l5 4L7 17" /></svg>
);
export const IconSun = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><circle cx="12" cy="12" r="4" /><path d="M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4" /></svg>
);
export const IconMoon = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M20 14.5A8 8 0 0 1 9.5 4 8 8 0 1 0 20 14.5z" /></svg>
);
export const IconUnlink = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M9 15l-2 2a3.5 3.5 0 0 1-5-5l2-2M15 9l2-2a3.5 3.5 0 0 1 5 5l-2 2M8 8 3 3M16 16l5 5" /></svg>
);
export const IconChevron = ({ s = 14, dir = 'down' }: I & { dir?: 'up' | 'down' | 'left' | 'right' }) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P} style={{ transform: `rotate(${{ down: 0, up: 180, left: 90, right: -90 }[dir]}deg)` }}><path d="M6 9l6 6 6-6" /></svg>
);
export const IconPlay = ({ s = 14 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" fill="currentColor"><path d="M7 4.5v15a1 1 0 0 0 1.5.86l12.5-7.5a1 1 0 0 0 0-1.72L8.5 3.64A1 1 0 0 0 7 4.5z" /></svg>
);
export const IconScan = ({ s = 14 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M3 7V4h3M21 7V4h-3M3 17v3h3M21 17v3h-3M3 12h18" /></svg>
);
export const IconDownload = ({ s = 14 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M12 3v12M7 10l5 5 5-5M4 20h16" /></svg>
);
export const IconClose = ({ s = 14 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M6 6l12 12M18 6 6 18" /></svg>
);
export const IconPlus = ({ s = 14 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M12 5v14M5 12h14" /></svg>
);
export const IconBoard = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><rect x="4" y="3" width="16" height="18" rx="2" /><rect x="9" y="6" width="6" height="6" rx="1" /><path d="M8 16h3M13 16h3M1.5 8h2.5M1.5 12h2.5M20 9h2.5M20 13h2.5" /></svg>
);
export const IconFlow = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M4 6h10M4 12h16M4 18h7" /><path d="m16 15 3 3-3 3" /><path d="M11 18h8" /></svg>
);
export const IconPlug = ({ s = 16 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="M9 2v5M15 2v5M6 7h12v4a6 6 0 0 1-12 0V7zM12 17v5" /></svg>
);
export const IconLog = ({ s = 14 }: I) => (
  <svg width={s} height={s} viewBox="0 0 24 24" {...P}><path d="m5 8 4 4-4 4M12 17h7" /></svg>
);

export function Rssi({ v }: { v: number | null | undefined }) {
  const bars = v == null ? 0 : v > -60 ? 4 : v > -70 ? 3 : v > -80 ? 2 : 1;
  return (
    <span className="rssi" data-tip={v == null ? undefined : `Signalstärke ${v} dBm\n> −60 gut · −60…−80 mittel · < −80 schwach`}>
      {[4, 7, 10, 13].map((h, i) => <i key={i} className={i < bars ? 'on' : ''} style={{ height: h }} />)}
    </span>
  );
}
