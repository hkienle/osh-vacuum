import { useEffect, useRef, useState } from 'react';
import { useStore, type Run, type RunStep } from '../store';
import { abortRun, claimRun, cmd } from '../net/bridge';
import { Btn, Dot, ResultTag, type ResSt } from '../ui/basic';
import { IconDownload, IconPlay } from '../ui/icons';
import { duration } from '../lib/fmt';
import { testComp } from '../board/model';
import { openComp } from '../nav';
import { RES_TIP, testTip, tip } from '../lib/tips';
import { ModeSwitch } from './wizard/Wizard';

export function useCheckRun(runId?: string | null): Run | undefined {
  return useStore((s) => {
    if (runId && s.runs[runId]) return s.runs[runId];
    let best: Run | undefined;
    for (const r of Object.values(s.runs)) if (r.name === 'check' && (!best || r.started > best.started)) best = r;
    return best;
  });
}

type GSt = 'wait' | 'run' | 'ask' | 'pass' | 'fail' | 'skip';
interface Group { test: string; st: GSt; steps: RunStep[] }

export function groupSteps(run: Run | undefined): Group[] {
  if (!run) return [];
  const map = new Map<string, RunStep[]>();
  for (const s of run.steps) map.set(s.test, [...(map.get(s.test) ?? []), s]);
  return [...map.entries()].map(([test, steps]) => {
    const sts = steps.map((s) => s.st);
    const st: GSt = sts.includes('ask') ? 'ask'
      : sts.includes('run') ? 'run'
      : sts.includes('fail') ? 'fail'
      : sts.every((x) => x === 'skip') ? 'skip'
      : 'pass';
    return { test, st, steps };
  });
}

/** Sub-test currently running in the newest open check (for marking on the board). */
export function useCheckCurrent(): string | undefined {
  const run = useCheckRun();
  if (!run || run.ended) return undefined;
  if (run.askTest) return run.askTest;
  const g = groupSteps(run).filter((x) => x.st === 'run' || x.st === 'ask');
  return g[g.length - 1]?.test;
}

const ST_RES: Partial<Record<GSt, ResSt>> = { run: 'run', ask: 'ask', pass: 'pass', fail: 'fail', skip: 'incomplete' };

export function Check() {
  const [runId, setRunId] = useState<string | null>(null);
  const run = useCheckRun(runId);
  const tests = useStore((s) => s.tests);
  const [report, setReport] = useState<string | null>(null);
  const [showReport, setShowReport] = useState(false);
  const times = useRef<Record<string, { t0: number; t1?: number }>>({});
  const running = run && !run.ended;

  useEffect(() => {
    if (!run?.ended) return;
    void cmd<unknown>('bk.report', {}, { quiet: true }).then((r) => {
      if (!r.ok) return;
      const d = r.data as string | { markdown?: string; md?: string } | null;
      setReport((typeof d === 'string' ? d : d?.markdown ?? d?.md) || null);
    });
  }, [run?.ended]);

  const start = async () => {
    setReport(null);
    times.current = {};
    const r = await cmd<{ run: number | string }>('bk.check');
    if (r.ok && r.data?.run !== undefined) {
      claimRun(r.data.run, 'check');
      setRunId(String(r.data.run));
    }
  };

  const groups = groupSteps(run);
  const label = (name: string) => tests.find((t) => t.name === name)?.label ?? name;
  // all known tests in backend order, merged with what the run reported
  const names = [...tests.map((t) => t.name), ...groups.map((g) => g.test).filter((t) => !tests.some((x) => x.name === t))];
  const rows = names.map((n) => groups.find((g) => g.test === n) ?? { test: n, st: 'wait' as GSt, steps: [] });
  const done = rows.filter((g) => g.st === 'pass' || g.st === 'fail' || g.st === 'skip').length;
  const now = Date.now();
  for (const g of rows) {
    const k = `${run?.run}:${g.test}`;
    if (g.st !== 'wait' && !times.current[k]) times.current[k] = { t0: now };
    if ((g.st === 'pass' || g.st === 'fail' || g.st === 'skip') && times.current[k] && !times.current[k].t1) times.current[k].t1 = now;
  }
  const verdict = run?.ended ? (run.verdict ?? (run.pass ? 'PASS' : 'FAIL')) : null;

  return (
    <div className="check">
      <div className="flow-head">
        <div className="flow-title">
          <h2>Platinen-Check</h2>
          <span className="mono faint" data-tip={'Fortschritt\nAbgeschlossene / alle Tests'}>{done}/{rows.length}</span>
          {verdict && <span className={`verdict v-${verdict}`} data-tip={tip(`Ergebnis: ${verdict}`, 'PASS: alle Tests bestanden', 'FAIL: mindestens ein Test fehlgeschlagen', 'UNVOLLSTÄNDIG: übersprungen oder abgebrochen', run?.ended && `Ende: ${new Date(run.ended).toLocaleTimeString('de-DE')}`)}>{verdict === 'INCOMPLETE' ? 'UNVOLLSTÄNDIG' : verdict}</span>}
          {run?.ended && <span className="faint" data-tip="Dauer des Laufs">{duration(run.ended - run.started)}</span>}
        </div>
        <span className="grow" />
        <ModeSwitch />
        {running && <Btn kind="danger" onClick={abortRun} title={'Abbrechen · bk.abort\nBeendet den Check, Ergebnis: unvollständig'}>Abbrechen</Btn>}
        <Btn kind="primary" onClick={start} disabled={!!running} title={tip('Platinen-Check starten · bk.check', `${rows.length} Tests nacheinander`, 'Rückfragen erscheinen unten (J / N)', 'Tests mit Akku-Bedarf werden ohne Akku übersprungen')} icon={<IconPlay s={11} />}>{running ? 'läuft …' : run ? 'Neu starten' : 'Starten'}</Btn>
      </div>
      <div className="progress">
        {rows.map((g) => <i key={g.test} className={`pg pg-${g.st}`} data-tip={`${label(g.test)}\n${g.st === 'wait' ? 'noch nicht gelaufen' : RES_TIP[ST_RES[g.st] ?? 'none'].split('\n')[0]}`} />)}
      </div>
      {run?.ended && run.msg && <div className="flow-msg">{run.msg}</div>}
      <div className="checklist">
        {rows.map((g, i) => {
          const tm = times.current[`${run?.run}:${g.test}`];
          const fails = g.steps.filter((s) => s.st === 'fail');
          const cur = g.steps.find((s) => s.st === 'run' || s.st === 'ask');
          const comp = testComp(g.test);
          return (
            <div key={g.test} className={`ck ck-${g.st}`}>
              <span className="ck-i mono">{String(i + 1).padStart(2, '0')}</span>
              <Dot st={ST_RES[g.st]} title={g.st === 'wait' ? 'Wartet\nnoch nicht gelaufen' : g.st === 'skip' ? 'Übersprungen\nzählt als unvollständig' : undefined} />
              <button className="ck-n" onClick={() => comp && openComp(g.test.startsWith('dev:') ? g.test : comp)} data-tip={tip(testTip(g.test, label(g.test)), comp && 'Klick: im Inspektor öffnen')}>{label(g.test)}</button>
              <span className="ck-steps" data-tip={g.steps.length ? tip(`Schritte ${label(g.test)}`, ...g.steps.filter((s) => s.step !== g.test).slice(0, 10).map((s) => `${s.step}: ${s.st === 'pass' ? 'ok' : s.st === 'fail' ? 'FAIL' : s.st === 'skip' ? 'übersprungen' : s.st}${s.msg ? ' · ' + s.msg : ''}`)) : undefined}>
                {cur ? <span className="txt-accent">{cur.step}</span>
                  : fails.length ? <span className="txt-bad">{fails.map((s) => `${s.step}${s.msg ? ': ' + s.msg : ''}`).join(' · ')}</span>
                  : g.st === 'skip' ? 'übersprungen'
                  : g.steps.length ? <span className="faint">{g.steps.filter((s) => s.step !== g.test).length} Schritte</span> : null}
              </span>
              <span className="ck-t mono" data-tip={tm ? 'Dauer dieses Tests' : undefined}>{tm ? duration((tm.t1 ?? now) - tm.t0) : ''}</span>
              <span className="ck-r">{g.st !== 'wait' && <ResultTag st={ST_RES[g.st]} />}</span>
            </div>
          );
        })}
        {rows.length === 0 && <div className="empty">keine Tests vom Backend</div>}
      </div>
      {report && (
        <div className="report">
          <div className="report-h">
            <button className="btn btn-sm btn-ghost" data-tip={'Bericht · bk.report\nMarkdown des letzten Checks'} onClick={() => setShowReport(!showReport)}>{showReport ? 'Bericht ausblenden' : 'Bericht anzeigen'}</button>
            <span className="grow" />
            <button className="btn btn-sm" data-tip={'Bericht speichern\nLädt den Bericht als .md-Datei herunter'} onClick={() => download(report)}><IconDownload s={12} />Bericht (.md)</button>
          </div>
          {showReport && <pre>{report}</pre>}
        </div>
      )}
    </div>
  );
}

function download(md: string) {
  const name = (md.match(/^#\s*(.+)$/m)?.[1] ?? 'bericht').replace(/[^\w.-]+/g, '_');
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([md], { type: 'text/markdown' }));
  a.download = `${name}_${new Date().toISOString().slice(0, 16).replace(/[:T]/g, '-')}.md`;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
