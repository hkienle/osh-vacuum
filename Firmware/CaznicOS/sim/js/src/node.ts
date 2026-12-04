/**
 * Node entry (Vitest, scripts): the in-process simulator with the .wasm read from disk, because Node and jsdom
 * cannot fetch it next to the module the way a browser does.
 */
/// <reference types="node" />
import { readFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { InProcessSimTransport, type InProcessOptions } from './in-process';
import { NOT_BUILT } from './core';

export { InProcessSimTransport, type InProcessOptions } from './in-process';
export { SimCore } from './core';

// Built from a path on purpose: bundlers rewrite `new URL(file, import.meta.url)` into a served asset URL.
const WASM = join(dirname(fileURLToPath(import.meta.url)), '../wasm/caznic-sim.wasm');

/** Loads the .wasm from disk for `InProcessSimTransport` (Node and jsdom cannot fetch it). */
export async function readSimWasm(): Promise<ArrayBuffer> {
  const wasm = await readFile(WASM).catch((error: unknown) => {
    throw new Error(NOT_BUILT, { cause: error });
  });
  return wasm.buffer.slice(wasm.byteOffset, wasm.byteOffset + wasm.byteLength) as ArrayBuffer;
}

/** Boots a fresh simulated device (empty storage, default configuration) and opens a transport to it. */
export async function openSim(options: Omit<InProcessOptions, 'wasmBinary'> = {}): Promise<InProcessSimTransport> {
  const transport = new InProcessSimTransport({ ...options, wasmBinary: await readSimWasm() });
  await transport.open();
  return transport;
}
