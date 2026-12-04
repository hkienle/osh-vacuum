/**
 * @caznic/sim – the CaznicOS firmware core compiled to WebAssembly, as a transport for the app (PLAN §7.9).
 *
 * Browser and desktop shells use `simProvider()` (a Web Worker per connection). Tests and scripts in Node import
 * `@caznic/sim/node` for the in-process variant with manual time.
 */
export { simProvider, WorkerSimTransport } from './worker-transport';
export { InProcessSimTransport } from './in-process';
export { SimCore, NOT_BUILT } from './core';
export type { ByteTransport, SimProvider } from './types';
