// measure.mjs – The spike's build run, shared by Node and the browser pages: builds a package twice (cold, then warm)
// and records times and memory. Memory is sampled whenever @yowasp/clang instantiates the next tool run: the runs
// themselves are synchronous, so nothing else gets a turn while one runs. Wasm memory never shrinks, so the size of
// the previous run's memory at that point is its peak.
import { buildPackage } from '../src/index.mjs';

function jsHeapNow() {
  if (typeof process !== 'undefined' && process.memoryUsage) return process.memoryUsage().heapUsed;
  return globalThis.performance?.memory?.usedJSHeapSize ?? null; // Chromium only
}

function hookMemories(stats) {
  const original = WebAssembly.instantiate;
  let last = [];
  const sample = () => {
    for (const mem of last) stats.wasmPeak = Math.max(stats.wasmPeak, mem.buffer.byteLength);
    const heap = jsHeapNow();
    if (heap !== null) stats.jsHeapPeak = Math.max(stats.jsHeapPeak ?? 0, heap);
  };
  WebAssembly.instantiate = async function (...args) {
    sample();
    const result = await original.apply(this, args);
    const instance = result instanceof WebAssembly.Instance ? result : result.instance;
    // Keep only the newest run's memories alive.
    if (instance) last = Object.values(instance.exports).filter((v) => v instanceof WebAssembly.Memory);
    return result;
  };
  return () => {
    sample();
    last = [];
    WebAssembly.instantiate = original;
  };
}

async function timed(files, stats) {
  const t0 = performance.now();
  const res = await buildPackage(files);
  return { ms: Math.round(performance.now() - t0), res, stats };
}

function toBase64(bytes) {
  let s = '';
  for (let k = 0; k < bytes.length; k += 0x8000) s += String.fromCharCode(...bytes.subarray(k, k + 0x8000));
  return btoa(s);
}

/**
 * Builds `files` cold and warm; the result is plain JSON. The engine's JSPI API is removed first, which shows that
 * the toolchain does not need it.
 */
export async function spikeRun(files) {
  const stats = { wasmPeak: 0, jsHeapPeak: null };
  const out = {
    crossOriginIsolated: globalThis.crossOriginIsolated ?? null,
    sharedArrayBuffer: typeof SharedArrayBuffer !== 'undefined',
    jspi: typeof WebAssembly.Suspending === 'function' || typeof WebAssembly.promising === 'function',
  };
  delete WebAssembly.Suspending;
  delete WebAssembly.promising;
  const unhook = hookMemories(stats);
  try {
    const cold = await timed(files, stats);
    const warm = await timed(files, stats);
    unhook();
    out.coldMs = cold.ms;
    out.warmMs = warm.ms;
    out.ok = cold.res.ok && warm.res.ok;
    out.diagnostics = [...cold.res.diagnostics, ...warm.res.diagnostics];
    out.sha256 = cold.res.sha256 ?? null;
    out.warmSha256 = warm.res.sha256 ?? null;
    out.wasm = cold.res.wasm ? toBase64(cold.res.wasm) : null;
    out.bytes = cold.res.wasm?.length ?? 0;
    out.wasmPeakBytes = stats.wasmPeak;
    out.jsHeapPeakBytes = stats.jsHeapPeak;
  } catch (e) {
    unhook();
    out.ok = false;
    out.error = String(e?.stack ?? e);
  }
  return out;
}
