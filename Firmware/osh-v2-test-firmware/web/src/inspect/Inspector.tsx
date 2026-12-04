import { useEffect, type ReactNode } from 'react';
import { useStore } from '../store';
import { nav, select } from '../nav';
import { COMPONENTS, devTestCandidates } from '../catalog';
import { compCandidates, useResult } from '../lib/tests';
import { Dot } from '../ui/basic';
import { DevicePage } from '../devices/DevicePage';
import { BatPage, BrushPage, BtnPage, LedPage } from './power';
import { MotPage, MotsigPage } from './motor';
import { WsPage } from './strip';
import { NtcPage, TempPage } from './temps';
import { ExpPage, I2cPage, SysPage } from './system';
import { Head } from './Head';
import { COMP_TIP, tip } from '../lib/tips';

const PAGES: Record<string, () => ReactNode> = {
  bat: BatPage, btn: BtnPage, led: LedPage, ws: WsPage, ntc: NtcPage, temp: TempPage,
  motsig: MotsigPage, tacho: MotsigPage, mot: MotPage, brush: BrushPage, i2c: I2cPage, exp: ExpPage, sys: SysPage,
};

export function Inspector() {
  const sel = nav.use((v) => v.sel);
  const devs = useStore((s) => s.devList);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const t = e.target as HTMLElement;
      if (e.key === 'Escape' && !nav.get().pin && !(t && (t.tagName === 'INPUT' || t.tagName === 'SELECT'))) nav.set({ sel: '' });
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  let body: ReactNode;
  if (!sel) body = <Empty />;
  else if (sel.startsWith('dev:')) {
    const d = devs.find((x) => 'dev:' + x.id === sel);
    body = d ? <DevicePage key={d.id} d={d} /> : <><Head title="Gerät" back={{ label: 'Qwiic', sel: 'i2c' }} pins={null} test={<span />} /><div className="ibody"><div className="empty">Gerät nicht mehr gewählt</div></div></>;
  } else {
    const Page = PAGES[sel];
    body = Page ? <Page /> : <Empty />;
  }
  return <div className="insp" key={sel}>{body}</div>;
}

/** Nothing selected: quiet hint, recently used and all components. */
function Empty() {
  const recent = nav.use((v) => v.recent);
  const devs = useStore((s) => s.devList);
  const label = (k: string) => (k.startsWith('dev:') ? devs.find((d) => 'dev:' + d.id === k)?.name : COMPONENTS.find((c) => c.key === k)?.label);
  const rec = recent.filter((k) => label(k));
  return (
    <div className="iempty">
      <div className="iempty-hint">
        <svg width="44" height="44" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="1.3" strokeLinecap="round" strokeLinejoin="round"><path d="M9 3.5v6M5.5 7l2 2M12.5 7l-2 2M12 12l7 2.5-3 1.2-1.2 3z" /><path d="M3 12h3" /></svg>
        <b>Stecker oder Bauteil anklicken</b>
        <span>Stecker zeigen ihre Pinbelegung, hier erscheinen Messwerte, Bedienung und Test.</span>
      </div>
      {rec.length > 0 && (
        <section className="iempty-sec">
          <h3 className="cap">Zuletzt</h3>
          <div className="iempty-list">{rec.map((k) => <CompLink key={k} k={k} label={label(k)!} />)}</div>
        </section>
      )}
      <section className="iempty-sec">
        <h3 className="cap">Alle Komponenten</h3>
        <div className="iempty-grid">
          {COMPONENTS.filter((c) => c.key !== 'sw' && c.key !== 'tacho').map((c) => <CompLink key={c.key} k={c.key} label={c.label} />)}
          {devs.map((d) => <CompLink key={d.id} k={'dev:' + d.id} label={d.name} />)}
        </div>
      </section>
    </div>
  );
}

function CompLink({ k, label }: { k: string; label: string }) {
  const res = useResult(k.startsWith('dev:') ? devTestCandidates(k.slice(4)) : compCandidates(k));
  return (
    <button className="clink" data-tip={tip(COMP_TIP[k] ?? label, 'Klick: im Inspektor öffnen')} onClick={() => select(k)}>
      <Dot st={res} />
      <span>{label}</span>
      <i>›</i>
    </button>
  );
}
