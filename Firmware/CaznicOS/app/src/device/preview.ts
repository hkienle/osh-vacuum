/**
 * Sends the working graph to the device as a live preview (PLAN §7.4, §9.6).
 *
 * Structural edits are debounced and sent as a whole document (`graph.load`); parameter edits go out immediately as
 * `graph.param`, throttled while a value is being dragged. Everything goes out in order, one request after another, so
 * a parameter change never overtakes the reload it belongs to. The device answers with its own validation and the new
 * graph generation, which are merged into the store.
 *
 * When a reload cannot be sent (the graph has problems, the device refused it) the device keeps running an older graph.
 * That is remembered as `graph.behind`, and the next edit sends the whole graph instead of a single parameter.
 */
import { z } from 'zod';
import type { ConfigDoc, ParamValue } from '../protocol/messages';
import { GraphLoadResult } from '../protocol/messages';
import { AppError } from '../protocol/errors';
import { getSession, type DeviceSession } from './session';
import { getState, patch } from '../state/store';
import { hasErrors } from '../model/validate';
import { reachesBeyond } from '../model/reach';

const LOAD_DEBOUNCE_MS = 150;
const PARAM_THROTTLE_MS = 50;
const ParamResult = z.looseObject({ g: z.number().optional() });
export const ArmResult = z.looseObject({ armed: z.boolean().optional() });

type Work = (session: DeviceSession, isCurrent: () => boolean) => Promise<void>;

class PreviewSync {
  private loadTimer: ReturnType<typeof setTimeout> | undefined;
  private pendingDoc: ConfigDoc | null = null;
  private readonly paramTimers = new Map<string, ReturnType<typeof setTimeout>>();
  private readonly paramValues = new Map<string, { node: string; param: string; value: ParamValue }>();
  private inFlight: Promise<void> = Promise.resolve();
  /** Bumped by `reset()`: work queued before a reset is dropped, answers that arrive after it are ignored. */
  private epoch = 0;
  /** The last graph this app loaded that the device took; null after a reset (it runs the stored one then). */
  private running: ConfigDoc | null = null;

  /** Schedules a full reload of the device graph from `doc`. */
  scheduleLoad(doc: ConfigDoc): void {
    this.pendingDoc = doc;
    this.cancelParams();
    clearTimeout(this.loadTimer);
    this.loadTimer = setTimeout(() => void this.flushLoad(), LOAD_DEBOUNCE_MS);
  }

  /** Schedules a live parameter change. Becomes a full reload when one is pending or the device is behind. */
  scheduleParam(node: string, param: string, value: ParamValue): void {
    if (this.pendingDoc || getState().graph.behind) {
      this.scheduleLoad(getState().graph.doc);
      return;
    }
    const key = `${node}.${param}`;
    this.paramValues.set(key, { node, param, value });
    if (this.paramTimers.has(key)) return;
    this.paramTimers.set(key, setTimeout(() => void this.flushParam(key), PARAM_THROTTLE_MS));
  }

  /** Sends the whole working graph now (after a reconnect, or when the user asks to). */
  async resend(): Promise<void> {
    this.scheduleLoad(getState().graph.doc);
    await this.flush();
  }

  /** Sends whatever is pending right now and waits until the device has it (used before Apply). */
  async flush(): Promise<void> {
    clearTimeout(this.loadTimer);
    if (this.pendingDoc) await this.flushLoad();
    for (const key of [...this.paramTimers.keys()]) await this.flushParam(key);
    await this.inFlight;
  }

  /**
   * Forgets pending work and waits for a request already under way. Call it before anything that replaces the device
   * graph from elsewhere (revert, switch, disconnect), so a late preview cannot overwrite what that installed.
   */
  async reset(): Promise<void> {
    this.epoch++;
    clearTimeout(this.loadTimer);
    this.pendingDoc = null;
    this.running = null;
    this.cancelParams();
    await this.inFlight;
    patch('graph', { behind: false });
  }

  // -------------------------------------------------------------------------------------------------------------------

  /** Queues `work` behind everything sent before; it is skipped when a reset or another session came in between. */
  private enqueue(work: Work): Promise<void> {
    const session = getSession();
    if (!session) return Promise.resolve();
    const epoch = this.epoch;
    const isCurrent = () => epoch === this.epoch && getSession() === session;
    this.inFlight = this.inFlight.then(() => (isCurrent() ? work(session, isCurrent) : undefined)).catch(() => undefined);
    return this.inFlight;
  }

  private async flushLoad(): Promise<void> {
    const doc = this.pendingDoc;
    this.pendingDoc = null;
    if (!doc) return;
    if (hasErrors(getState().graph.problems)) {
      patch('graph', { behind: true });
      return;
    }
    await this.enqueue((session, isCurrent) => this.load(session, doc, isCurrent));
  }

  private async load(session: DeviceSession, doc: ConfigDoc, isCurrent: () => boolean): Promise<void> {
    patch('graph', { syncing: true });
    try {
      await this.disarmForNewModules(session, doc);
      const result = await session.ownChange(async () => {
        const answer = await session.sendDocument('graph.load', JSON.stringify(doc), {}, GraphLoadResult);
        if (isCurrent() && answer.g !== undefined) patch('graph', { generation: answer.g });
        return answer;
      });
      if (!isCurrent()) return;
      patch('graph', { deviceProblems: result.problems, behind: hasErrors(result.problems) });
      if (!hasErrors(result.problems)) this.running = doc;
      await session.refreshStatus();
    } catch (error) {
      if (isCurrent()) this.reportLoadError(error);
    } finally {
      patch('graph', { syncing: false });
    }
  }

  /**
   * The arm covers what the person confirmed. A preview that adds an actuator or a module that commands its own (a relay
   * board, a J40 driver that sends) drops it first, so arming asks again and names it. Firmware since M25 drops the arm
   * itself on such a swap; older firmware keeps it, and the app talks to both.
   */
  private async disarmForNewModules(session: DeviceSession, doc: ConfigDoc): Promise<void> {
    const { device, catalog, configs } = getState();
    if (!device.sys?.safety.armed) return;
    const reaching = (d: ConfigDoc | null) =>
      (d?.nodes ?? []).filter((n) => reachesBeyond(catalog.index.get(n.type))).map((n) => `${n.id}:${n.type}`);
    const before = new Set(reaching(this.running ?? configs.stored));
    if (reaching(doc).every((key) => before.has(key))) return;
    const answer = await session.client.request('safety.arm', { armed: false }, { schema: ArmResult });
    session.setArmed(answer.armed ?? false);
  }

  private async flushParam(key: string): Promise<void> {
    clearTimeout(this.paramTimers.get(key));
    this.paramTimers.delete(key);
    const change = this.paramValues.get(key);
    this.paramValues.delete(key);
    if (!change) return;
    await this.enqueue((session, isCurrent) => this.sendParam(session, change, isCurrent));
  }

  private async sendParam(session: DeviceSession, change: { node: string; param: string; value: ParamValue }, isCurrent: () => boolean) {
    try {
      await session.ownChange(async () => {
        const result = await session.client.request('graph.param', change, { schema: ParamResult });
        if (isCurrent() && result.g !== undefined) patch('graph', { generation: result.g });
      });
    } catch (error) {
      // A parameter the device cannot change live falls back to a full reload.
      if (isCurrent() && error instanceof AppError && error.code !== 'disconnected') this.scheduleLoad(getState().graph.doc);
    }
  }

  private reportLoadError(error: unknown): void {
    if (!(error instanceof AppError) || error.code === 'disconnected') return;
    patch('graph', { behind: true });
    if (error.code === 'invalid_graph') {
      const details = (Array.isArray(error.details) ? error.details : []) as { rule?: string; msg?: string; node?: string }[];
      patch('graph', {
        deviceProblems: details.map((d) => ({ rule: d.rule ?? 'device', severity: 'error' as const, msg: d.msg ?? error.message, ...(d.node ? { node: d.node } : {}) })),
      });
    } else {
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
