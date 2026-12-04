import type { ReactNode } from 'react';
import { nav, openPinout, select } from '../nav';
import { CONNECTORS } from '../board/pinout';
import { compCandidates } from '../lib/tests';
import { TestButton } from '../ui/TestButton';
import { IconClose } from '../ui/icons';
import { refTip, tip } from '../lib/tips';

/** Inspector head: name, refs, pinout mini-table, test button + result, close. */
export function Head({ comp, title, refs = [], sub, chips, pins, test, back, closable = true }: {
  comp?: string; title: ReactNode; refs?: string[]; sub?: ReactNode; chips?: ReactNode; pins?: [string, string][] | null;
  test?: ReactNode; back?: { label: string; sel: string }; closable?: boolean;
}) {
  const ref0 = refs[0];
  const conn = ref0 ? CONNECTORS[ref0] : undefined;
  const pinList = pins === null ? null : pins ?? conn?.pins.map((p): [string, string] => [p.n, p.net]);
  return (
    <header className="ihead">
      <div className="ihead-top">
        {back && <button className="crumb" data-tip={`Zurück zu ${back.label}`} onClick={() => select(back.sel)}>{back.label}<span>›</span></button>}
        <h2>{title}</h2>
        {refs.map((r) => <span key={r} className="reftag" data-tip={refTip(r)}>{r}</span>)}
        {sub && <span className="ihead-sub">{sub}</span>}
        {chips}
        <span className="grow" />
        {test ?? (comp && <TestButton candidates={compCandidates(comp)} from={ref0} />)}
        {closable && <button className="icon-btn" data-tip={'Schließen (Esc)\nInspektor leeren, Auswahl auf der Platine aufheben'} onClick={() => nav.set({ sel: '' })}><IconClose /></button>}
      </div>
      {pinList && pinList.length > 0 && (
        <div className="pins">
          {pinList.map(([p, s]) => {
            const pin = conn?.pins.find((x) => x.n === p);
            return <span key={p} className={`pin-t ${pin ? 'pk-' + pin.kind : ''}`} data-tip={pin ? tip(`${conn!.ref}.${pin.n} · ${pin.net}`, pin.fn, pin.dir !== '–' && pin.dir) : undefined}><i>{p}</i>{s}</span>;
          })}
          {conn && <button className="btn btn-sm btn-ghost pin-open" data-tip={tip(`Pinbelegung ${conn.ref}`, 'Steckeransicht, Pintabelle mit Live-Werten', 'und Lage auf der Platine')} onClick={() => openPinout(conn.ref)}>Pinbelegung {conn.ref}</button>}
        </div>
      )}
    </header>
  );
}
