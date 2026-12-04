import { useState } from 'react';
import { useStore } from '../store';
import { findTest, useLatestRun, useResult } from '../lib/tests';
import { openBriefing } from './Briefing';
import { cmd } from '../net/bridge';
import { ResultTag, type ResSt } from './basic';
import { IconPlay } from './icons';
import { RES_TIP, testTip, tip } from '../lib/tips';
import { hhmmss, duration } from '../lib/fmt';

/**
 * Test button with result. With a matching backend test it opens the briefing first (what happens, what you need,
 * the steps), which then starts `bk.test`; devices without one run `dev.test` directly. `from`: the board ref the
 * button belongs to (shown in the briefing, e.g. JP60 → Motorsignal).
 */
export function TestButton({ candidates, devId, from }: { candidates: string[]; devId?: string; from?: string }) {
  const tests = useStore((s) => s.tests);
  const name = findTest(tests, candidates);
  const result = useResult(candidates);
  const run = useLatestRun(name);
  const [direct, setDirect] = useState<{ pass: boolean; msg?: string } | null>(null);
  const [busy, setBusy] = useState(false);
  const running = run && !run.ended;

  const go = async () => {
    if (name) {
      openBriefing(name, from);
      return;
    }
    setBusy(true);
    setDirect(null);
    try {
      if (devId) {
        const r = await cmd<{ pass: boolean; msg?: string }>('dev.test', { dev: devId });
        if (r.ok && r.data) setDirect(r.data);
      }
    } finally {
      setBusy(false);
    }
  };

  const shown: ResSt | undefined = direct ? (direct.pass ? 'pass' : 'fail') : running ? (run.st === 'ask' ? 'ask' : 'run') : result;
  const step = running ? run.steps.find((s) => s.st === 'run' || s.st === 'ask') : undefined;
  const failed = run?.ended ? run.steps.filter((s) => s.st === 'fail') : [];
  const info = tests.find((t) => t.name === name);
  const title = !name && !devId ? 'Prüfen\nKein passender Test im Backend' : tip(
    name ? testTip(name, info?.label) : `Gerätetest ${devId}\nAutomatischer Teil (dev.test)`,
    `Befehl: ${name ? `bk.test ${name}` : `dev.test ${devId}`}`,
    info?.needs && info.needs !== 'any' && `Braucht: ${info.needs === 'bat' ? 'Akku / Netzteil an J10' : 'nur USB'}`,
    `Ergebnis: ${RES_TIP[shown ?? 'none'].split('\n')[0]}`,
    run && `Letzter Lauf: ${hhmmss(run.started)}${run.ended ? ` · ${duration(run.ended - run.started)}` : ''}`,
    running ? 'Läuft gerade' : name ? 'Klick: Ablauf ansehen und starten' : 'Klick: Test starten',
  );
  const msg = running ? step?.step ?? 'läuft' : direct?.msg ?? (failed.length ? failed.map((f) => f.step).join(', ') : '');
  return (
    <span className="testbtn">
      {msg && <span className="testbtn-msg" data-tip={failed.map((f) => `${f.step}: ${f.msg ?? 'FAIL'}`).join('\n') || msg}>{msg}</span>}
      <ResultTag st={shown} title={tip(RES_TIP[shown ?? 'none'], run?.ended && `Letzter Lauf: ${hhmmss(run.ended)}`, failed.length > 0 && `Fehlgeschlagen: ${failed.map((f) => f.step).join(', ')}`)} />
      <button type="button" className={`btn btn-sm ${busy || running ? 'busy' : ''}`} disabled={(!name && !devId) || busy || !!running} data-tip={title} onClick={go}>
        <IconPlay s={10} />Prüfen
      </button>
    </span>
  );
}
