// Briefing before a single test: what it does, what to prepare, the steps (you vs. automatic), then start.
import { useEffect, useRef, useState } from 'react';
import { useStore } from '../store';
import { createStore } from '../lib/mini';
import { startTest, useLatestRun } from '../lib/tests';
import { parseStep, planSteps } from '../flows/wizard/plan';
import { IconClose, IconPlay } from './icons';
import { hhmmss } from '../lib/fmt';

/** Open briefing: test name and the board ref the user came from (e.g. JP60). */
export const brief = createStore({ name: '', from: '' });

export const openBriefing = (name: string, from = '') => brief.set({ name, from });

/** Refs that are checked inside a test with a different name: say so, otherwise the mapping is a riddle. */
const REF_NOTE: Record<string, string> = {
  JP60: 'JP60 wird im Test Motorsignal geprüft: Die Jumperkappe liefert V_MOT, also die Pull-ups für RX und TACHO und den Pegel an J61 Pin 2. Ohne Kappe schlägt der Schritt „Ruhepegel“ fehl und Pin 2 zeigt 0 V.',
  TP60: 'TP60 (V_MOT) wird im Test Schalter beim Schritt MOT mitgemessen.',
  D23: 'D23 (MAIN) wird im Test Schalter geprüft: Sie leuchtet, sobald MOT an ist.',
  D28: 'D28 (SEC) wird im Test Schalter geprüft: Sie leuchtet, sobald BRUSH an ist.',
};

export function Briefing() {
  const { name, from } = brief.use((v) => v);
  const tests = useStore((s) => s.tests);
  const bat = useStore((s) => s.tel?.bat.src === 'bat');
  const info = tests.find((t) => t.name === name);
  const run = useLatestRun(name || null);
  const last = useStore((s) => (name ? s.lastResult[name] : undefined));
  const [busy, setBusy] = useState(false);
  const box = useRef<HTMLDivElement>(null);
  const close = () => brief.set({ name: '', from: '' });
  const running = !!run && !run.ended;

  const start = async () => {
    if (busy || running) return;
    setBusy(true);
    const r = await startTest(name);
    setBusy(false);
    if (r.ok) close();
  };

  useEffect(() => {
    if (!name) return;
    const prev = document.activeElement as HTMLElement | null;
    box.current?.querySelector<HTMLElement>('.brief-start')?.focus();
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'Escape') { e.stopPropagation(); e.preventDefault(); close(); }
    };
    window.addEventListener('keydown', onKey, true);
    return () => {
      window.removeEventListener('keydown', onKey, true);
      prev?.focus?.();
    };
  }, [name]);

  if (!name || !info) return null;
  const label = info.label ?? name;
  const note = from && (REF_NOTE[from] ?? (!(info.where ?? []).includes(from) ? `${from} wird im Test ${label} mitgeprüft.` : ''));
  const plan = run?.ended ? planSteps(info, run.steps) : (info.steps ?? []).map((s) => ({ ...parseStep(s), st: 'wait' as const, live: [] }));
  const needsBat = info.needs === 'bat';
  const verdict = run?.ended ? run.verdict ?? (run.pass ? 'PASS' : 'FAIL') : null;
  return (
    <div className="modal-bg brief-bg" onMouseDown={(e) => e.target === e.currentTarget && close()}>
      <div className="brief" role="dialog" aria-modal="true" aria-label={`Test ${label}`} ref={box}>
        <header className="brief-h">
          <div>
            <span className="cap">Einzeltest{from ? ` · von ${from}` : ''}</span>
            <h2>{label}</h2>
          </div>
          <span className="grow" />
          <button className="icon-btn" data-tip="Schließen (Esc)" onClick={close}><IconClose /></button>
        </header>
        {note && <div className="brief-note">{note}</div>}
        {info.about && <p className="brief-about">{info.about}</p>}
        {needsBat && (
          <div className={`brief-bat ${bat ? 'ok' : 'warn'}`}>
            <span className={`chip ${bat ? 'chip-ok' : 'chip-warn'}`}>braucht Akku</span>
            {bat ? 'Akku erkannt, der Test kann laufen.' : 'Kein Akku an J10 erkannt: der Test wird sofort übersprungen.'}
          </div>
        )}
        <div className="brief-cols">
          <section>
            <h3>Du brauchst</h3>
            {info.prep?.length ? <ul className="brief-prep">{info.prep.map((p) => <li key={p}>{p}</li>)}</ul> : <p className="faint">nichts außer der Platine</p>}
          </section>
          <section>
            <h3>Ablauf{verdict ? ' · letzter Lauf' : ''}</h3>
            <ol className="brief-steps">
              {plan.map((p, i) => (
                <li key={i} className={`bs-${p.st}`}>
                  <span className="brief-n mono">{p.st === 'pass' ? '✓' : p.st === 'fail' ? '✗' : p.st === 'skip' ? '–' : i + 1}</span>
                  <span className="brief-t">{p.text}{p.live.some((l) => l.msg) && <small>{p.live.map((l) => l.msg).filter(Boolean).join(' · ')}</small>}</span>
                  {p.who && <span className={`ws-who ws-who-${p.who}`}>{p.who === 'du' ? 'du' : 'automatisch'}</span>}
                </li>
              ))}
            </ol>
          </section>
        </div>
        {verdict ? (
          <div className={`brief-last v-${verdict}`}>
            Letzter Lauf {hhmmss(run!.ended!)}: <b>{verdict === 'PASS' ? 'bestanden' : verdict === 'FAIL' ? 'fehlgeschlagen' : 'unvollständig'}</b>
          </div>
        ) : last && (
          <div className={`brief-last v-${last === 'pass' ? 'PASS' : last === 'fail' ? 'FAIL' : 'INCOMPLETE'}`}>
            Im letzten Platinen-Check: <b>{last === 'pass' ? 'bestanden' : last === 'fail' ? 'fehlgeschlagen' : 'unvollständig'}</b>
          </div>
        )}
        <footer className="brief-f">
          <span className="brief-hint">Fragen erscheinen unten als Karte · antworten mit <kbd>J</kbd> / <kbd>N</kbd></span>
          <span className="grow" />
          <button className="btn" onClick={close}>Abbrechen</button>
          <button className="btn btn-primary btn-lg brief-start" disabled={busy || running} onClick={start}><IconPlay s={12} />{running ? 'läuft …' : verdict ? 'Erneut starten' : 'Test starten'}</button>
        </footer>
      </div>
    </div>
  );
}
