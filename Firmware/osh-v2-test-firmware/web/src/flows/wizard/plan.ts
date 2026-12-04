// Planned steps of a test (bk.tests `steps`) matched with the live step messages of a run.
import type { RunStep } from '../../store';
import type { TestInfo } from '../../proto';

export type Who = 'du' | 'auto' | null;
export type PSt = 'wait' | 'run' | 'ask' | 'pass' | 'fail' | 'skip';

export interface PlanStep {
  text: string;
  who: Who;
  st: PSt;
  /** Live steps the backend reported for this planned step (several for e.g. "3V3_EXT und 5V_EXT an"). */
  live: RunStep[];
}

/** "TP15 und TP16 messen (du)" → text + who. */
export function parseStep(s: string): { text: string; who: Who } {
  const m = s.match(/^(.*?)\s*\((du|automatisch)\)\s*$/);
  if (!m) return { text: s, who: null };
  return { text: m[1], who: m[2] === 'du' ? 'du' : 'auto' };
}

/**
 * Live step name (as the backend publishes it) → index of the planned step. The backend names its steps tersely
 * ("TP15 / TP16", "RX (IO18)"), the plan in words; this table ties them together. Unknown names fall back to word overlap.
 */
const MAP: Record<string, [RegExp, number][]> = {
  system: [[/^Flash/, 0], [/^PSRAM/, 1], [/^Firmware/, 2]],
  schalter: [[/^(3V3|5V)_EXT/, 0], [/^TP15/, 1], [/^MOT/, 2], [/^BRUSH/, 3]],
  akku: [[/^INA237/, 0], [/^Spannung/, 1], [/^Ruhestrom/, 2], [/^Alarm/, 3]],
  taster: [[/TRIG/, 0], [/PLUS/, 1], [/MINUS/, 2], [/BOOT/, 3]],
  status_leds: [[/STAT/, 0]],
  led_leiste: [[/^Farben/, 0], [/^Reihenfolge/, 1]],
  ntc: [[/^NTC/, 0]],
  temperaturen: [[/^ESP32/, 0], [/^INA237/, 1]],
  i2c: [[/^Leitungen/, 0], [/^INA237/, 1], [/^Scan/, 2]],
  motorsignal: [[/^(Vorbereitung|Motorsignal|Ruhepegel)/, 0], [/^RX/, 1], [/^TACHO/, 2], [/^Tacho-Zähler/, 3], [/^TX/, 4]],
  j40: [[/^(Jumper|J40)$/, 0], [/./, 1]],
  buerste: [[/^(Vorbereitung|Bürste)$/, 0], [/^Strom/, 1], [/^Lauf/, 2]],
  motor: [[/^(Vorbereitung|Motor)$/, 0], [/^(Strom|Drehzahl)/, 1], [/^Lauf/, 2]],
};

const words = (s: string) => new Set(s.toLowerCase().split(/[^\p{L}\p{N}_]+/u).filter((w) => w.length > 1));

function matchIdx(test: string, step: string, plan: string[]): number {
  const table = MAP[test];
  if (table) for (const [re, i] of table) if (re.test(step) && i < plan.length) return i;
  if (test.startsWith('dev:')) {
    if (step === 'Automatisch') return 0;
  }
  const w = words(step);
  let best = -1;
  let score = 0;
  plan.forEach((p, i) => {
    const n = [...words(p)].filter((x) => w.has(x)).length;
    if (n > score) { score = n; best = i; }
  });
  return best;
}

function agg(live: RunStep[]): PSt {
  if (!live.length) return 'wait';
  const sts = live.map((l) => l.st);
  for (const k of ['ask', 'run', 'fail', 'skip'] as const) if (sts.includes(k)) return k;
  return 'pass';
}

/**
 * Planned steps with live status. Live steps the plan does not know ("Abbruch", "Fehler", device prompts) are appended
 * as their own rows so nothing the backend reports gets lost.
 */
export function planSteps(info: TestInfo | undefined, live: RunStep[]): PlanStep[] {
  const plan = info?.steps ?? [];
  const rows: PlanStep[] = plan.map((s) => ({ ...parseStep(s), st: 'wait', live: [] }));
  const extra: PlanStep[] = [];
  let devNext = 1;
  for (const l of live) {
    let i = matchIdx(info?.name ?? l.test, l.step, plan);
    if (i < 0 && (info?.name ?? '').startsWith('dev:') && devNext < plan.length) i = devNext++;
    if (i >= 0) rows[i].live.push(l);
    else extra.push({ text: l.step, who: null, st: 'wait', live: [l] });
  }
  for (const r of [...rows, ...extra]) r.st = agg(r.live);
  return [...rows, ...extra];
}

/** Number of operator steps ("du") a test will ask for. */
export const duCount = (t: TestInfo) => (t.steps ?? []).filter((s) => parseStep(s).who === 'du').length;
