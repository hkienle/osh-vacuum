import { useStore, type Run, type TestResult } from '../store';
import { COMPONENTS, devTestCandidates } from '../catalog';
import type { TestInfo } from '../proto';
import { claimRun, cmd } from '../net/bridge';

export function findTest(tests: TestInfo[], candidates: string[]): string | null {
  for (const c of candidates) if (tests.some((t) => t.name === c)) return c;
  return null;
}

export const compCandidates = (key: string) => COMPONENTS.find((c) => c.key === key)?.tests ?? [key];

/** Result of the last finished run of any of the candidate test names. */
export function useResult(candidates: string[]): TestResult | undefined {
  return useStore((s) => {
    for (const c of candidates) if (s.lastResult[c]) return s.lastResult[c];
    return undefined;
  });
}

export function useCompResult(key: string) {
  return useResult(compCandidates(key));
}

export function useDevResult(id: string) {
  return useResult(devTestCandidates(id));
}

/** Latest run of a given test name (for showing live progress next to a Test button). */
export function useLatestRun(name: string | null): Run | undefined {
  return useStore((s) => {
    if (!name) return undefined;
    let best: Run | undefined;
    for (const r of Object.values(s.runs)) if (r.name === name && (!best || r.started > best.started)) best = r;
    return best;
  });
}

export async function startTest(name: string) {
  const r = await cmd<{ run: number | string }>('bk.test', { name });
  if (r.ok && r.data) claimRun(r.data.run, name);
  return r;
}
