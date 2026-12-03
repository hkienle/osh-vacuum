/**
 * Sends the working graph to the device as a live preview (PLAN §7.4, §9.6).
 *
 * Structural edits are debounced and sent as a whole document (`graph.load`); parameter edits go out immediately as
 * `graph.param`, throttled while a value is being dragged. The device answers with its own validation and the new
 * graph generation, which are merged into the store.
 */
import { z } from 'zod';
import type { ConfigDoc, ParamValue } from '../protocol/messages';
import { GraphLoadResult } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import { getSession } from './session';
import { getState, patch } from '../state/store';
import { hasErrors } from '../model/validate';

const LOAD_DEBOUNCE_MS = 150;
const PARAM_THROTTLE_MS = 50;

class PreviewSync {
  private loadTimer: ReturnType<typeof setTimeout> | undefined;
  private pendingDoc: ConfigDoc | null = null;
  private readonly paramTimers = new Map<string, ReturnType<typeof setTimeout>>();
  private readonly paramValues = new Map<string, { node: string; param: string; value: ParamValue }>();
  private inFlight: Promise<void> = Promise.resolve();

  /** Schedules a full reload of the device graph from `doc`. */
  scheduleLoad(doc: ConfigDoc): void {
    this.pendingDoc = doc;
    this.cancelParams();
    clearTimeout(this.loadTimer);
    this.loadTimer = setTimeout(() => void this.flushLoad(), LOAD_DEBOUNCE_MS);
  }

  /** Schedules a live parameter change. Folded into a pending reload if there is one. */
  scheduleParam(node: string, param: string, value: ParamValue): void {
    if (this.pendingDoc) {
      this.scheduleLoad(getState().graph.doc);
      return;
    }
    const key = `${node}.${param}`;
    this.paramValues.set(key, { node, param, value });
    if (this.paramTimers.has(key)) return;
    this.paramTimers.set(key, setTimeout(() => void this.flushParam(key), PARAM_THROTTLE_MS));
  }

  /** Sends whatever is pending right now and waits until the device has it (used before Apply). */
  async flush(): Promise<void> {
    clearTimeout(this.loadTimer);
    if (this.pendingDoc) await this.flushLoad();
    for (const key of [...this.paramTimers.keys()]) await this.flushParam(key);
    await this.inFlight;
  }

  /** Forgets pending work (on disconnect or when the device graph is replaced from elsewhere). */
  reset(): void {
    clearTimeout(this.loadTimer);
    this.pendingDoc = null;
    this.cancelParams();
  }

  // -------------------------------------------------------------------------------------------------------------------

  private async flushLoad(): Promise<void> {
    const doc = this.pendingDoc;
    this.pendingDoc = null;
    const session = getSession();
    if (!doc || !session || hasErrors(getState().graph.problems)) return;
    this.inFlight = this.inFlight.then(async () => {
      patch('graph', { syncing: true });
      try {
        const result = await session.sendDocument('graph.load', JSON.stringify(doc), {}, GraphLoadResult);
        patch('graph', { deviceProblems: result.problems, ...(result.g !== undefined ? { generation: result.g } : {}) });
        await session.refreshStatus();
      } catch (error) {
        this.reportLoadError(error);
      } finally {
        patch('graph', { syncing: false });
      }
    });
    await this.inFlight;
  }

  private async flushParam(key: string): Promise<void> {
    clearTimeout(this.paramTimers.get(key));
    this.paramTimers.delete(key);
    const change = this.paramValues.get(key);
    this.paramValues.delete(key);
    const session = getSession();
    if (!change || !session) return;
    try {
      const result = await session.client.request('graph.param', change, { schema: z.looseObject({ g: z.number().optional() }) });
      if (result.g !== undefined) patch('graph', { generation: result.g });
    } catch (error) {
      // A parameter the device cannot change live falls back to a full reload.
      if (error instanceof AppError && error.code !== 'disconnected') this.scheduleLoad(getState().graph.doc);
    }
  }

  private reportLoadError(error: unknown): void {
    if (error instanceof AppError && error.code === 'invalid_graph') {
      const details = (error.details ?? []) as { rule?: string; msg?: string; node?: string }[];
      patch('graph', {
        deviceProblems: details.map((d) => ({ rule: d.rule ?? 'device', severity: 'error' as const, msg: d.msg ?? error.message, ...(d.node ? { node: d.node } : {}) })),
      });
    } else if (error instanceof AppError && error.code !== 'disconnected') {
      patch('graph', { deviceProblems: [{ rule: 'device', severity: 'error', msg: error.message }] });
    }
  }

  private cancelParams(): void {
    for (const timer of this.paramTimers.values()) clearTimeout(timer);
    this.paramTimers.clear();
    this.paramValues.clear();
  }
}

export const preview = new PreviewSync();
