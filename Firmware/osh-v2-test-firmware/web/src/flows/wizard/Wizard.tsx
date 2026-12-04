// Platinen-Check as a step-by-step wizard: start page (test plan), running (rail · current test · board), end page.
import { useEffect, useMemo, useRef, useState, type ReactNode } from 'react';
import { useStore, type Run, type RunStep } from '../../store';
import type { TestInfo, Verdict } from '../../proto';
import { Board, cropFor } from '../../board/Board';
import { AskBody, askKind } from '../../shell/AskDock';
import { IconDownload, IconPlay } from '../../ui/icons';
import { duration } from '../../lib/fmt';
import { useCheckRun } from '../Check';
import { duCount, parseStep, planSteps, type PlanStep } from './plan';
import { abortWizard, download, fetchReport, inlineAsk, newCheck, retryFailed, startCheck, useRun, wiz } from './state';

type RSt = 'wait' | 'run' | 'ask' | 'pass' | 'fail' | 'incomplete';
interface Row { name: string; info?: TestInfo; label: string; st: RSt; steps: RunStep[]; run?: Run; retried?: boolean }

const V_ST: Record<Verdict, RSt> = { PASS: 'pass', FAIL: 'fail', INCOMPLETE: 'incomplete' };
const V_TXT: Record<Verdict, string> = { PASS: 'Bestanden', FAIL: 'Fehlgeschlagen', INCOMPLETE: 'Unvollständig' };
const ST_TXT: Record<RSt, string> = { wait: 'kommt noch', run: 'läuft', ask: 'wartet auf dich', pass: 'bestanden', fail: 'fehlgeschlagen', incomplete: 'unvollständig' };

function fromSteps(steps: RunStep[]): RSt {
  const sts = steps.map((s) => s.st);
  if (sts.includes('fail')) return 'fail';
  if (sts.includes('skip')) return 'incomplete';
  return steps.length ? 'pass' : 'wait';
}

function checkRows(tests: TestInfo[], run: Run | undefined): Row[] {
  const names = [...tests.map((t) => t.name)];
  for (const s of run?.steps ?? []) if (s.test !== 'check' && !names.includes(s.test)) names.push(s.test);
  return names.map((name) => {
    const info = tests.find((t) => t.name === name);
    const steps = run ? run.steps.filter((s) => s.test === name) : [];
    const v = run?.subs?.[name];
    let st: RSt = v ? V_ST[v] : steps.some((s) => s.st === 'ask') ? 'ask' : steps.length ? 'run' : 'wait';
    if (!v && run?.ended) st = fromSteps(steps);
    return { name, info, label: info?.label ?? name, st, steps };
  });
}

function retryRows(tests: TestInfo[], names: string[], runs: Record<string, string>, all: Record<string, Run>): Row[] {
  return names.map((name) => {
    const info = tests.find((t) => t.name === name);
    const run = runs[name] ? all[runs[name]] : undefined;
    const st: RSt = !run ? 'wait' : run.ended ? (run.verdict ? V_ST[run.verdict] : fromSteps(run.steps)) : run.st === 'ask' ? 'ask' : 'run';
    return { name, info, label: info?.label ?? name, st, steps: run?.steps ?? [], run, retried: true };
  });
}

const overall = (rows: Row[]): Verdict =>
  rows.some((r) => r.st === 'fail') ? 'FAIL' : rows.some((r) => r.st === 'incomplete' || r.st === 'wait') ? 'INCOMPLETE' : 'PASS';

// ---------------------------------------------------------------------------------------------------------------

export function Wizard() {
  const w = wiz.use((v) => v);
  const tests = useStore((s) => s.tests);
  const runs = useStore((s) => s.runs);
  const latest = useCheckRun();
  const runId = w.runId ?? (latest && !latest.ended ? latest.run : null);
  // a check started elsewhere (CLI, other window) is adopted, so its end page stays
  useEffect(() => {
    if (!w.runId && runId) wiz.set({ runId });
  }, [w.runId, runId]);
  const run = useRun(runId);
  const retry = w.retry;
  const phase: 'start' | 'run' | 'end' = retry && !retry.done ? 'run' : !run ? 'start' : !run.ended ? 'run' : 'end';

  const base = useMemo(() => checkRows(tests, run), [tests, run]);
  const rRows = useMemo(() => (retry ? retryRows(tests, retry.names, retry.runs, runs) : []), [tests, retry, runs]);
  const rows = phase === 'run' && retry ? rRows : base.map((r) => rRows.find((x) => x.name === r.name && x.st !== 'wait') ?? r);
  const askRun = phase !== 'run' ? undefined : retry ? rRows.find((r) => r.st === 'ask')?.run : run?.st === 'ask' ? run : undefined;

  // the open question is shown inline: keep the floating dock away for this run
  const inlineId = askRun?.run;
  useEffect(() => {
    inlineAsk.set({ runs: inlineId ? [inlineId] : [] });
    return () => inlineAsk.set({ runs: [] });
  }, [inlineId]);

  useEffect(() => {
    if (run?.ended && !retry && !w.report) void fetchReport().then((md) => md && wiz.set({ report: md }));
  }, [run?.ended, retry, w.report]);

  return (
    <div className="wiz">
      {phase === 'start' && <WizStart tests={tests} />}
      {phase === 'run' && <WizRun rows={rows} askRun={askRun} retry={!!retry} started={run?.started} />}
      {phase === 'end' && <WizEnd rows={rows} run={run!} retried={!!retry} report={w.report} open={w.open} />}
    </div>
  );
}

export function ModeSwitch() {
  const mode = wiz.use((v) => v.mode);
  return (
    <div className="seg wiz-mode" role="tablist" aria-label="Ansicht">
      <button className={mode === 'wizard' ? 'active' : ''} role="tab" aria-selected={mode === 'wizard'} data-tip={'Wizard\nSchritt für Schritt durch den Check'} onClick={() => wiz.set({ mode: 'wizard' })}>Wizard</button>
      <button className={mode === 'table' ? 'active' : ''} role="tab" aria-selected={mode === 'table'} data-tip={'Tabelle\nAlle Tests als kompakte Prüfliste'} onClick={() => wiz.set({ mode: 'table' })}>Tabelle</button>
    </div>
  );
}

function Head({ title, sub, right }: { title: string; sub?: string; right?: ReactNode }) {
  return (
    <header className="wiz-head">
      <div>
        <h2>{title}</h2>
        {sub && <p>{sub}</p>}
      </div>
      <span className="grow" />
      {right}
      <ModeSwitch />
    </header>
  );
}

// ---------- start ----------

const plural = (n: number, one: string, many: string) => `${n} ${n === 1 ? one : many}`;

function WizStart({ tests }: { tests: TestInfo[] }) {
  const bat = useStore((s) => s.tel?.bat.src === 'bat');
  const [busy, setBusy] = useState(false);
  const runs = tests.filter((t) => bat || t.needs !== 'bat');
  const skipped = tests.length - runs.length;
  const ops = runs.reduce((n, t) => n + duCount(t), 0);
  const go = async () => {
    setBusy(true);
    await startCheck();
    setBusy(false);
  };
  return (
    <div className="wiz-start">
      <header className="wiz-head">
        <div>
          <h2>Platinen-Check</h2>
          <p className="wiz-meta">
            <span>{plural(runs.length, 'Test', 'Tests')}</span>
            <span>{plural(ops, 'manueller Schritt', 'manuelle Schritte')}</span>
            <span className={bat ? 'txt-ok' : 'txt-warn'} data-tip={bat ? 'Akku an J10 erkannt\nAlle Tests laufen' : 'Kein Akku an J10\nTests mit Last werden übersprungen'}>{bat ? 'Akku erkannt' : `kein Akku · ${plural(skipped, 'Test', 'Tests')} übersprungen`}</span>
          </p>
        </div>
        <span className="grow" />
        <ModeSwitch />
        <button className="btn btn-primary wiz-big" disabled={busy || !tests.length} onClick={go} data-tip={'Check starten · bk.check\nTests laufen nacheinander, bei manuellen Schritten hält der Check an und sagt dir, was zu tun ist'}><IconPlay s={13} />Check starten</button>
      </header>

      <table className="wiz-table">
        <thead>
          <tr><th className="c-i">#</th><th>Test</th><th>Prüfumfang</th><th>Voraussetzung</th><th className="c-r">Ablauf</th></tr>
        </thead>
        <tbody>
          {tests.map((t, i) => {
            const skip = !bat && t.needs === 'bat';
            const n = duCount(t);
            const total = t.steps?.length ?? 0;
            return (
              <tr key={t.name} className={skip ? 'skip' : ''}>
                <td className="c-i mono">{String(i + 1).padStart(2, '0')}</td>
                <td className="c-t">{t.label ?? t.name}{t.needs === 'bat' && <span className={`chip ${skip ? 'chip-warn' : 'chip-muted'}`} data-tip={'Braucht Akku oder Netzteil an J10\nOhne Akku wird der Test übersprungen'}>{skip ? 'übersprungen' : 'Akku'}</span>}</td>
                <td className="c-a">{t.about}</td>
                <td className="c-p">{t.prep?.length ? t.prep.join(' · ') : <span className="faint">–</span>}</td>
                <td className="c-r">
                  <span className="wiz-flow" data-tip={`${plural(total, 'Schritt', 'Schritte')}\n${n ? plural(n, 'manueller', 'manuelle') + ', der Rest automatisch' : 'alle automatisch'}`}>
                    {(t.steps ?? []).map((s, k) => <i key={k} className={parseStep(s).who === 'du' ? 'm' : ''} />)}
                  </span>
                  <span className="wiz-flow-t">{n ? `${n} manuell` : 'automatisch'}</span>
                </td>
              </tr>
            );
          })}
        </tbody>
      </table>
      <p className="wiz-legend"><span className="wiz-flow"><i /></span>automatischer Schritt <span className="wiz-flow"><i className="m" /></span>manueller Schritt: du misst, schaust oder drückst und bestätigst</p>
    </div>
  );
}

// ---------- running ----------

function StIcon({ st, who, n }: { st: RSt | PlanStep['st']; who?: PlanStep['who']; n?: number }) {
  if (st === 'run' || st === 'ask') return <i className={`wst wst-${st}`}>{st === 'ask' ? '!' : ''}</i>;
  const g = st === 'pass' ? '✓' : st === 'fail' ? '✗' : st === 'skip' || st === 'incomplete' ? '–' : n ?? '';
  return <i className={`wst wst-${st} ${who === 'du' ? 'wst-du' : ''}`}>{g}</i>;
}

const WHO_TXT = { du: 'manuell', auto: 'automatisch' } as const;

function WizRun({ rows, askRun, retry, started }: { rows: Row[]; askRun?: Run; retry: boolean; started?: number }) {
  const bat = useStore((s) => s.tel?.bat.src === 'bat');
  const [ending, setEnding] = useState(false);
  let cur = rows.findIndex((r) => r.st === 'run' || r.st === 'ask');
  if (cur < 0) cur = rows.findIndex((r) => r.st === 'wait');
  if (cur < 0) cur = rows.length - 1;
  const row = rows[cur];
  const prev = [...rows.slice(0, cur)].reverse().find((r) => r.st !== 'wait');
  const finished = rows.filter((r) => r.st === 'pass' || r.st === 'fail' || r.st === 'incomplete').length;
  const ask = askRun;
  const where = ask?.askWhere?.length ? ask.askWhere : row?.info?.where ?? [];

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== 'Escape' || document.querySelector('.modal-bg, .brief-bg')) return;
      e.preventDefault();
      setEnding((v) => !v);
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, []);

  return (
    <div className="wiz-run">
      <aside className="wiz-rail">
        <div className="wiz-rail-h">
          <span className="cap">{retry ? 'Wiederholung' : 'Platinen-Check'}</span>
          <span className="mono">{finished}/{rows.length}</span>
        </div>
        <div className="wiz-bar"><i style={{ width: `${(finished / Math.max(1, rows.length)) * 100}%` }} /></div>
        <ol>
          {rows.map((r, i) => (
            <li key={r.name} className={`wr wr-${r.st} ${i === cur ? 'cur' : ''}`} data-tip={`${r.label}\n${ST_TXT[r.st]}${!bat && r.info?.needs === 'bat' ? '\nohne Akku: wird übersprungen' : ''}`}>
              <StIcon st={i === cur && r.st === 'wait' ? 'run' : r.st} />
              <span className="wr-n">{r.label}</span>
              {!bat && r.info?.needs === 'bat' && r.st === 'wait' && <small>ohne Akku</small>}
            </li>
          ))}
        </ol>
      </aside>

      <main className="wiz-main">
        <div className="wiz-bar-top">
          <span className="wiz-count">Test {cur + 1} von {rows.length}</span>
          {started && <Elapsed since={started} />}
          <span className="grow" />
          <div className="wiz-end-wrap">
            <button className={`btn wiz-stop ${ending ? 'on' : ''}`} onClick={() => setEnding((v) => !v)} data-tip={'Check beenden · Esc\nFragt vorher nach'}><i className="wiz-stop-i" />Check beenden<kbd>Esc</kbd></button>
            {ending && (
              <div className="wiz-confirm" role="alertdialog" aria-label="Check beenden">
                <b>Check jetzt beenden?</b>
                <p>Der laufende Test wird abgebrochen und alle Ausgänge werden abgeschaltet. Bisherige Ergebnisse bleiben erhalten, der Check gilt als unvollständig.</p>
                <div>
                  <button className="btn" onClick={() => setEnding(false)} autoFocus>Weiter prüfen</button>
                  <button className="btn btn-bad" onClick={() => { setEnding(false); void abortWizard(); }}>Beenden</button>
                </div>
              </div>
            )}
          </div>
        </div>
        {prev && <PrevResult row={prev} />}
        {row && <CurrentCard row={row} ask={ask} />}
      </main>

      <aside className="wiz-board">
        <BoardPanel refs={where} title={ask ? 'Hier an der Platine' : 'Betroffene Stellen'} />
      </aside>
    </div>
  );
}

function Elapsed({ since }: { since: number }) {
  const [, tick] = useState(0);
  useEffect(() => {
    const t = setInterval(() => tick((x) => x + 1), 1000);
    return () => clearInterval(t);
  }, []);
  return <span className="wiz-elapsed mono" data-tip="Laufzeit des Checks">{duration(Date.now() - since)}</span>;
}

function PrevResult({ row }: { row: Row }) {
  const plan = planSteps(row.info, row.steps);
  const bad = plan.filter((p) => p.st === 'fail' || p.st === 'skip');
  return (
    <div className={`wiz-prev wiz-prev-${row.st}`} key={row.name}>
      <StIcon st={row.st} />
      <span className="wiz-prev-t">Vorheriger Test <b>{row.label}</b> {ST_TXT[row.st]}</span>
      {bad.length > 0 && <span className="wiz-prev-m">{bad.map((p) => `${p.text}: ${p.live.map((l) => l.msg).filter(Boolean).join(', ') || (p.st === 'skip' ? 'übersprungen' : 'FAIL')}`).join(' · ')}</span>}
    </div>
  );
}

/**
 * The current test as a numbered list of its steps. The active step opens up in place: either the instruction with the
 * answer buttons (manual) or a progress line (automatic). Finished steps show their result in one line.
 */
function CurrentCard({ row, ask }: { row: Row; ask?: Run }) {
  const plan = planSteps(row.info, row.steps);
  const running = plan.findIndex((p) => p.st === 'run');
  const asking = plan.findIndex((p) => p.st === 'ask');
  const next = plan.findIndex((p) => p.st === 'wait');
  const active = ask ? (asking >= 0 ? asking : -1) : running >= 0 ? running : next;
  const askBlock = ask && (
    <div className={`wiz-ask kind-${askKind(ask)}`} role="dialog" aria-live="assertive" aria-label="Prüfschritt">
      <AskBody run={ask} inline onAbort={() => void abortWizard()} />
    </div>
  );
  return (
    <section className={`wiz-card ${ask ? 'asking' : ''}`}>
      <h2 className="wiz-title">{row.label}</h2>
      {row.info?.about && <p className="wiz-about">{row.info.about}</p>}
      {ask && active < 0 && askBlock}
      <ol className="wiz-steps">
        {plan.map((p, i) => {
          const isActive = i === active;
          const st = isActive && !ask ? 'run' : p.st;
          const msg = p.live.map((l) => (p.live.length > 1 || l.step !== p.text ? `${l.step}${l.msg ? ': ' + l.msg : ''}` : l.msg)).filter(Boolean).join(' · ');
          return (
            <li key={i} className={`ws ws-${st} ${isActive ? 'active' : ''}`}>
              <div className="ws-row">
                <StIcon st={st} who={p.who} n={i + 1} />
                <span className="ws-t">{p.text}</span>
                {p.who && <span className={`ws-who ws-who-${p.who}`}>{WHO_TXT[p.who]}</span>}
                <span className="ws-m">{st === 'ask' ? 'wartet auf dich' : st === 'run' ? 'läuft …' : st === 'wait' ? '' : msg}</span>
              </div>
              {isActive && ask && <div className="ws-body">{askBlock}</div>}
              {isActive && !ask && <div className="ws-body"><div className="wiz-auto"><i className="spinner" /><span>{p.who === 'du' ? 'Wird vorbereitet, gleich kommt deine Anweisung …' : 'Läuft automatisch, du musst nichts tun.'}</span></div></div>}
            </li>
          );
        })}
      </ol>
    </section>
  );
}

function BoardPanel({ refs, title }: { refs: string[]; title: string }) {
  const box = useRef<HTMLDivElement>(null);
  const [aspect, setAspect] = useState(0.8);
  useEffect(() => {
    const el = box.current;
    if (!el) return;
    const ro = new ResizeObserver(() => el.clientHeight && setAspect(el.clientWidth / el.clientHeight));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  const view = cropFor(refs, aspect, 34, 8);
  return (
    <div className="wiz-bp">
      <div className="wiz-bp-h">
        <span className="cap">{title}</span>
        <span className="wiz-bp-refs">{refs.map((r) => <span key={r} className="askcard-ref">{r}</span>)}</span>
      </div>
      <div className="wiz-bp-zoom" ref={box}>
        <Board markRefs={refs} view={view} tags still />
      </div>
      <div className="wiz-bp-over">
        <Board markRefs={refs} frame={view} still />
        <small>{view ? 'Lage des Ausschnitts auf der Platine' : 'Ganze Platine'}</small>
      </div>
    </div>
  );
}

// ---------- end ----------

function WizEnd({ rows, run, retried, report, open }: { rows: Row[]; run: Run; retried: boolean; report: string | null; open: string }) {
  const v = retried ? overall(rows) : run.verdict ?? overall(rows);
  const failed = rows.filter((r) => r.st === 'fail' || r.st === 'incomplete');
  const n = (st: RSt) => rows.filter((r) => r.st === st).length;
  const aborted = run.steps.some((s) => s.step === 'Abbruch') || run.msg === 'abgebrochen';
  return (
    <div className="wiz-end">
      <Head title="Platinen-Check" sub={`Beendet ${new Date(run.ended!).toLocaleTimeString('de-DE', { hour: '2-digit', minute: '2-digit' })} · Dauer ${duration(run.ended! - run.started)}${retried ? ' · mit Wiederholung' : ''}`} />
      <div className={`wiz-verdict v-${v}`}>
        <StIcon st={V_ST[v]} />
        <div>
          <b>{V_TXT[v]}</b>
          <span>{n('pass')} bestanden · {n('fail')} fehlgeschlagen · {n('incomplete') + n('wait')} unvollständig{aborted ? ' · abgebrochen' : ''}</span>
        </div>
        <span className="grow" />
        <button className="btn btn-lg" disabled={!report} onClick={() => report && download(report)} data-tip={'Bericht herunterladen · bk.report\nMarkdown mit allen Schritten'}><IconDownload s={14} />Bericht herunterladen</button>
        {failed.length > 0 && <button className="btn btn-lg" onClick={() => void retryFailed(failed.map((r) => r.name))} data-tip={`Fehlgeschlagene wiederholen\n${failed.map((r) => r.label).join(', ')}\nlaufen nacheinander als Einzeltests`}>Fehlgeschlagene wiederholen ({failed.length})</button>}
        <button className="btn btn-primary btn-lg" onClick={newCheck}>Neuer Check</button>
      </div>
      <ul className="wiz-results">
        {rows.map((r) => {
          const isOpen = open === r.name;
          const plan = planSteps(r.info, r.steps);
          const bad = plan.filter((p) => p.st === 'fail' || p.st === 'skip');
          return (
            <li key={r.name} className={`wre wre-${r.st} ${isOpen ? 'open' : ''}`}>
              <button className="wre-h" aria-expanded={isOpen} onClick={() => wiz.set({ open: isOpen ? '' : r.name })}>
                <StIcon st={r.st} />
                <b>{r.label}</b>
                <span className="wre-tag">{r.retried && <span className="chip chip-accent">wiederholt</span>}</span>
                <span className="wre-m">{bad.length ? bad.map((p) => `${p.text}: ${p.live.map((l) => l.msg).filter(Boolean).join(', ') || (p.st === 'skip' ? 'übersprungen' : 'FAIL')}`).join(' · ') : r.st === 'wait' ? 'nicht gelaufen' : ''}</span>
                <span className={`wre-st txt-${r.st === 'pass' ? 'ok' : r.st === 'fail' ? 'bad' : 'warn'}`}>{ST_TXT[r.st]}</span>
              </button>
              {isOpen && (
                <ol className="wiz-steps sm">
                  {plan.map((p, i) => (
                    <li key={i} className={`ws ws-${p.st}`}><div className="ws-row">
                      <StIcon st={p.st} who={p.who} n={i + 1} />
                      <span className="ws-t">{p.text}</span>
                      {p.who && <span className={`ws-who ws-who-${p.who}`}>{WHO_TXT[p.who]}</span>}
                      <span className="ws-m">{p.st === 'wait' ? 'nicht gelaufen' : p.live.map((l) => (l.step !== p.text || p.live.length > 1 ? `${l.step}${l.msg ? ': ' + l.msg : ''}` : l.msg)).filter(Boolean).join(' · ')}</span>
                    </div></li>
                  ))}
                </ol>
              )}
            </li>
          );
        })}
      </ul>
    </div>
  );
}
