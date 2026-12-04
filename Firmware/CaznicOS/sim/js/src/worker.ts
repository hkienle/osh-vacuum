/**
 * The simulator's Web Worker (PLAN §7.9): runs the WebAssembly core off the page's thread, in real time scaled by
 * `sim.time`, and passes bytes in and out. Started and stopped by `WorkerSimTransport`.
 */
/// <reference lib="webworker" />
import { SimCore } from './core';
import { SlotClock } from './clock';
import { TxBuffer } from './tx-buffer';
import type { FromWorker, ToWorker } from './types';

/** How often the worker advances the device. Slots are 5 ms, so each tick runs about two. */
const TICK_MS = 10;
/** Most slots run in one tick; a worker that fell further behind (throttled tab) skips ahead. */
const MAX_CATCH_UP = 40;

const scope = self as unknown as DedicatedWorkerGlobalScope;
const output = new TxBuffer();
let core: SimCore | null = null;
let timer: ReturnType<typeof setInterval> | undefined;

function post(message: FromWorker): void {
  if (message.type === 'tx') scope.postMessage(message, [message.bytes.buffer]);
  else scope.postMessage(message);
}

function flushOutput(): void {
  const bytes = output.take();
  if (bytes) post({ type: 'tx', bytes });
}

async function start(persist: boolean): Promise<void> {
  try {
    core = await SimCore.load({ persist, onTx: (bytes) => output.push(bytes) });
  } catch (error) {
    post({ type: 'failed', message: error instanceof Error ? error.message : String(error) });
    return;
  }
  const running = core;
  const clock = new SlotClock(running.slotMs, MAX_CATCH_UP, performance.now());
  timer = setInterval(() => {
    const slots = clock.take(performance.now(), running.speed);
    if (slots > 0) running.step(slots * running.slotMs);
    flushOutput();
  }, TICK_MS);
  flushOutput();
  post({ type: 'ready' });
}

async function stop(): Promise<void> {
  clearInterval(timer);
  if (core) {
    core.stop();
    await core.save().catch(() => undefined);
    core = null;
  }
  post({ type: 'closed' });
}

scope.onmessage = (event: MessageEvent<ToWorker>) => {
  const message = event.data;
  switch (message.type) {
    case 'open':
      void start(message.persist);
      break;
    case 'rx':
      core?.receive(message.bytes);
      break;
    case 'close':
      void stop();
      break;
  }
};
