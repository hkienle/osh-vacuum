/**
 * The in-browser simulator transport (PLAN §7.9). Provided by @caznic/sim once the WASM core is built (M6);
 * until then the shell offers no simulator.
 */
import type { TransportProvider } from '@caznic/app';

export function simulatorProvider(): TransportProvider[] {
  return [];
}
