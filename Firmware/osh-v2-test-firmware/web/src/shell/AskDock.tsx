import { useEffect, useState } from 'react';
import { useStore, type Run } from '../store';
import { abortRun, cmd, markAnswered } from '../net/bridge';
import { inlineAsk } from '../flows/wizard/state';

const WAIT: Record<string, string> = { btn: 'Taster', dev: 'Gerät', level: 'Pegel an J61' };

export function useOpenAsk(): Run | undefined {
  return useStore((s) => {
    let found: Run | undefined;
    for (const r of Object.values(s.runs)) if (r.st === 'ask' && r.ask && !r.ended) found = r;
    return found;
  });
}

export const askKind = (run: Run) => run.askKind ?? (run.wait ? 'action' : 'confirm');

/** Floating operator question. Hidden while the check wizard shows the same question inline. */
export function AskDock() {
  const run = useOpenAsk();
  const inline = inlineAsk.use((v) => v.runs);
  if (!run || inline.includes(run.run)) return null;
  return (
    <div className={`askcard kind-${askKind(run)}`} role="dialog" aria-live="assertive" aria-label="Prüfschritt">
      <AskBody run={run} />
    </div>
  );
}

/**
 * Question body with answer buttons and keys (J = Ja / Bereit, N = Nein / Überspringen). Used by the floating dock and
 * inline in the wizard; only one of them is mounted for a run, so the keys are bound once.
 */
export function AskBody({ run, inline = false, onAbort }: { run: Run; inline?: boolean; onAbort?(): void }) {
  const tests = useStore((s) => s.tests);
  const [busy, setBusy] = useState(false);
  const label = (n: string) => (n === 'check' ? 'Platinen-Check' : tests.find((t) => t.name === n)?.label ?? n);
  const kind = askKind(run);

  const answer = async (ok: boolean) => {
    if (busy) return;
    setBusy(true);
    const r = await cmd<{ answered?: boolean }>('bk.answer', { run: run.run, ask: run.askId, ok });
    setBusy(false);
    if (r.ok && r.data?.answered !== false) markAnswered(run.run, run.askId, ok);
  };

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const t = e.target as HTMLElement;
      if (t && (t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' || t.tagName === 'SELECT' || t.isContentEditable)) return;
      if (e.metaKey || e.ctrlKey || e.altKey) return;
      const k = e.key.toLowerCase();
      if (k === 'j' && kind !== 'action') { e.preventDefault(); void answer(true); }
      if (k === 'n') { e.preventDefault(); void answer(false); }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [run.run, run.askId, kind, busy]);

  const K = KIND[kind];
  const test = tests.find((t) => t.name === (run.askTest ?? run.name));
  const steps = test?.steps ?? [];
  const stepIdx = run.askStep ? steps.findIndex((x) => x.toLowerCase().startsWith(run.askStep!.toLowerCase().split(' ')[0])) : -1;
  return (
    <>
      <div className="askcard-top">
        <span className="askcard-kind">{K.label}</span>
        {inline ? null : (
          <span className="askcard-crumbs">
            {label(run.name)}
            {run.askTest && run.askTest !== run.name && <> › {label(run.askTest)}</>}
            {run.askStep && <> › <b>{run.askStep}</b></>}
            {stepIdx >= 0 && <span className="askcard-n"> · Schritt {stepIdx + 1}/{steps.length}</span>}
          </span>
        )}
      </div>
      <div className="askcard-q">{run.ask}</div>
      <div className="askcard-grid">
        {run.askDo && <><span className="askcard-k">Anleitung</span><span className="askcard-v">{run.askDo}</span></>}
        {run.askExpect && <><span className="askcard-k">Erwartet</span><span className="askcard-v askcard-expect">{run.askExpect}</span></>}
        {run.askWhere && run.askWhere.length > 0 && <>
          <span className="askcard-k">Wo</span>
          <span className="askcard-v askcard-where">
            {run.askWhere.map((r) => <span key={r} className="askcard-ref" data-tip={`${r}\nAuf der Platine markiert`}>{r}</span>)}
            <span className="faint">{inline ? 'rechts markiert' : 'auf der Platine markiert'}</span>
          </span>
        </>}
      </div>
      <div className="askcard-btns">
        {!inline && <button className="btn btn-ghost" disabled={busy} onClick={() => void (onAbort ? onAbort() : abortRun())} data-tip={'Ganzen Lauf abbrechen\nErgebnis: unvollständig\nAusgänge werden abgeschaltet'}>Lauf abbrechen</button>}
        <span className="grow" />
        {kind === 'action' && <span className="askcard-wait"><i className="spinner" />wartet auf {WAIT[run.wait ?? ''] ?? 'Hardware'} …</span>}
        {kind === 'action' && <button className="btn" disabled={busy} onClick={() => answer(false)} data-tip={'Schritt überspringen · Taste N\nZählt als übersprungen'}>Überspringen<kbd>N</kbd></button>}
        {kind === 'prep' && <>
          <button className="btn" disabled={busy} onClick={() => answer(false)} data-tip={'Diesen Teil überspringen · Taste N'}>Überspringen<kbd>N</kbd></button>
          <button className="btn btn-primary btn-lg" disabled={busy} onClick={() => answer(true)} data-tip={'Vorbereitet, weiter · Taste J'}>Bereit, weiter<kbd>J</kbd></button>
        </>}
        {(kind === 'confirm' || kind === 'measure') && <>
          <button className="btn btn-bad btn-lg" disabled={busy} onClick={() => answer(false)} data-tip={'Stimmt nicht · Taste N\nSchritt wird FAIL'}>Nein, stimmt nicht<kbd>N</kbd></button>
          <button className="btn btn-ok btn-lg" disabled={busy} onClick={() => answer(true)} data-tip={'Stimmt · Taste J\nSchritt wird PASS'}>Ja, stimmt<kbd>J</kbd></button>
        </>}
      </div>
    </>
  );
}

const KIND: Record<string, { label: string; hint: string }> = {
  confirm: { label: 'Prüfen und bestätigen', hint: 'Schau auf die Platine und antworte mit Ja oder Nein.' },
  measure: { label: 'Messen und bestätigen', hint: 'Miss mit dem Multimeter und antworte mit Ja oder Nein.' },
  prep: { label: 'Vorbereiten', hint: 'Bereite das vor, dann „Bereit, weiter“.' },
  action: { label: 'Aktion an der Platine', hint: 'Der Schritt wird von selbst grün, sobald die Platine es erkennt.' },
};
