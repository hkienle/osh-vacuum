// UI state of the check wizard: which run it shows, retries of failed tests, the report.
import { createStore } from '../../lib/mini';
import { loadRaw, save } from '../../lib/local';
import { getState, toast, useStore, type Run } from '../../store';
import { abortRun, claimRun, cmd } from '../../net/bridge';

export interface Retry { names: string[]; runs: Record<string, string>; done: boolean; stopped?: boolean }

export const wiz = createStore(
  {
    mode: loadRaw<'wizard' | 'table'>('checkMode', 'wizard'),
    /** Check run the wizard shows; null = start page. */
    runId: null as string | null,
    retry: null as Retry | null,
    report: null as string | null,
    /** Test opened on the end page. */
    open: '' as string,
  },
  (v) => save('checkMode', v.mode),
);

/** Runs whose open question the wizard shows inline (the floating AskDock stays hidden for those). */
export const inlineAsk = createStore({ runs: [] as string[] });

export async function startCheck() {
  wiz.set({ report: null, retry: null, open: '' });
  const r = await cmd<{ run: number | string }>('bk.check');
  if (r.ok && r.data?.run !== undefined) {
    claimRun(r.data.run, 'check');
    wiz.set({ runId: String(r.data.run) });
  }
}

export function newCheck() {
  wiz.set({ runId: null, retry: null, report: null, open: '' });
}

export async function fetchReport(): Promise<string | null> {
  const r = await cmd<unknown>('bk.report', {}, { quiet: true });
  if (!r.ok) return null;
  const d = r.data as string | { markdown?: string } | null;
  return (typeof d === 'string' ? d : d?.markdown) || null;
}

const waitEnd = (runId: string) =>
  new Promise<Run | undefined>((res) => {
    const t = setInterval(() => {
      const r = getState().runs[runId];
      if (!r || r.ended) { clearInterval(t); res(r); }
    }, 200);
  });

/** Run the failed tests again, one `bk.test` after the other; the reports are appended to the check report. */
export async function retryFailed(names: string[]) {
  const retry: Retry = { names, runs: {}, done: false };
  wiz.set({ retry, open: '' });
  let report = wiz.get().report ?? '';
  for (const n of names) {
    const cur = wiz.get().retry;
    if (cur?.names !== names || cur.stopped) break;
    // the backend finishes a test a moment after its "done": retry while it still reports busy
    let r = await cmd<{ run: number | string }>('bk.test', { name: n }, { quiet: true });
    for (let i = 0; i < 25 && !r.ok && /läuft bereits/.test(r.err ?? ''); i++) {
      await new Promise((res) => setTimeout(res, 200));
      r = await cmd<{ run: number | string }>('bk.test', { name: n }, { quiet: true });
    }
    if (!r.ok || r.data?.run === undefined) {
      toast('err', `bk.test ${n}: ${r.err ?? 'Fehler'}`);
      break;
    }
    claimRun(r.data.run, n);
    const id = String(r.data.run);
    retry.runs = { ...retry.runs, [n]: id };
    wiz.set({ retry: { ...wiz.get().retry!, runs: retry.runs } });
    await waitEnd(id);
    const md = await fetchReport();
    if (md) report += `\n\n---\n\n## Wiederholung\n\n${md.replace(/^# /m, '### ')}`;
  }
  if (wiz.get().retry?.names === names) wiz.set({ retry: { ...wiz.get().retry!, done: true }, report: report || null });
}

export async function abortWizard() {
  const r = wiz.get().retry;
  if (r && !r.done) wiz.set({ retry: { ...r, stopped: true } });
  await abortRun();
}

export function useRun(id: string | null | undefined): Run | undefined {
  return useStore((s) => (id ? s.runs[id] : undefined));
}

export function download(md: string) {
  const name = (md.match(/^#\s*(.+)$/m)?.[1] ?? 'bericht').replace(/[^\w.-]+/g, '_');
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([md], { type: 'text/markdown' }));
  a.download = `${name}_${new Date().toISOString().slice(0, 16).replace(/[:T]/g, '-')}.md`;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
