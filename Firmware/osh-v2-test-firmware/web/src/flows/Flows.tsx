import { useStore } from '../store';
import { nav, openComp, openPinout, select, type Flow } from '../nav';
import { isConnector } from '../board/pinout';
import { Board } from '../board/Board';
import { refsInText, testComp } from '../board/model';
import { AskDock, useOpenAsk } from '../shell/AskDock';
import { Check, useCheckCurrent, useCheckRun } from './Check';
import { Vacuum } from './Vacuum';
import { Steps } from './Steps';
import { tip } from '../lib/tips';
import { Wizard } from './wizard/Wizard';
import { wiz } from './wizard/state';

export function Flows() {
  const flow = nav.use((v) => v.flow);
  const cur = useCheckCurrent();
  const mark = testComp(cur);
  const ask = useOpenAsk();
  const refs = ask?.askWhere?.length ? ask.askWhere : refsInText(ask?.ask, ask?.askStep);
  const tests = useStore((s) => s.tests);
  const curLabel = cur && (tests.find((t) => t.name === cur)?.label ?? cur);
  const mode = wiz.use((v) => v.mode);
  if (flow === 'check' && mode === 'wizard') {
    return (
      <div className="view-flows wiz-mode-on">
        <FlowList flow={flow} />
        <Wizard />
        <AskDock />
      </div>
    );
  }
  return (
    <div className="view-flows">
      <FlowList flow={flow} />
      <div className="work">
        <div className="work-scroll">
          {flow === 'check' && <Check />}
          {flow === 'vac' && <Vacuum />}
          {flow === 'steps' && <Steps />}
        </div>
        <AskDock />
      </div>
      <div className="flows-board">
        <Board marks={mark && mark !== 'sw' ? [mark] : []} markRefs={refs} onSelect={(c) => { if (c) openComp(c); }} onOpen={(c, ref) => { if (isConnector(ref)) { select(c); openPinout(ref); } else openComp(c); }} />
        {mark && <div className="board-note" data-tip={'Geprüfte Stelle\nDas Bauteil des laufenden Tests ist auf der Platine markiert\nTestpunkte aus der Frage sind beschriftet'}><i className="dot dot-accent dot-pulse" />prüft {curLabel}{refs.length ? ` · ${refs.join(', ')}` : ''}</div>}
      </div>
    </div>
  );
}

function FlowList({ flow }: { flow: Flow }) {
  const run = useCheckRun();
  const vac = useStore((s) => s.tel?.vac);
  const steps = useStore((s) => s.stepsRun);
  const checkSub = !run ? 'alle Komponenten' : !run.ended ? (run.st === 'ask' ? 'wartet auf Antwort' : 'läuft …') : run.verdict === 'INCOMPLETE' ? 'unvollständig' : run.verdict ?? (run.pass ? 'PASS' : 'FAIL');
  const checkLvl = !run ? '' : !run.ended ? 'accent' : run.verdict === 'PASS' || (!run.verdict && run.pass) ? 'ok' : run.verdict === 'INCOMPLETE' ? 'warn' : 'bad';
  const items: { k: Flow; label: string; sub: string; lvl: string; tip: string }[] = [
    { k: 'check', label: 'Platinen-Check', sub: checkSub, lvl: checkLvl, tip: tip('Platinen-Check · bk.check', 'Alle Komponententests nacheinander, mit Rückfragen', 'Am Ende Bericht als Markdown', `Stand: ${checkSub}`) },
    { k: 'vac', label: 'Sauger-Bedienung', sub: vac?.on ? (vac.run ? `Stufe ${vac.stage}` : 'wartet auf TRIG') : 'aus', lvl: vac?.on ? 'accent' : '', tip: tip('Sauger-Bedienung · vac', 'Firmware steuert Motor wie im Gerät:', 'TRIG startet, PLUS / MINUS wählen die Stufe', 'Schutz: Unterspannung, NTC-Grenze') },
    { k: 'steps', label: 'Stufen-Messung', sub: !steps ? 'Strom, Leistung, rpm' : steps.st === 'run' ? 'misst …' : `${steps.rows.length} Stufen`, lvl: steps?.st === 'run' ? 'accent' : '', tip: tip('Stufen-Messung · bk.steps', 'Fährt die Stufen nacheinander an', 'Misst je Stufe Spannung, Strom, Leistung, Drehzahl') },
  ];
  return (
    <nav className="flowlist">
      <span className="cap">Abläufe</span>
      {items.map((it) => (
        <button key={it.k} className={`flowitem ${flow === it.k ? 'active' : ''}`} data-tip={it.tip} onClick={() => nav.set({ flow: it.k })}>
          <b>{it.label}</b>
          <small className={it.lvl ? `txt-${it.lvl}` : ''}>{it.sub}</small>
        </button>
      ))}
    </nav>
  );
}
