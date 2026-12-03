/**
 * The transport providers available in this app instance: the shell's (USB, Bluetooth) plus the built-in simulator.
 * `mountApp` fills this once; the connect screen and the `connection.*` commands read it.
 */
import type { TransportKind, TransportProvider } from '../platform';

const providers = new Map<TransportKind, TransportProvider>();

export function setProviders(list: readonly TransportProvider[]): void {
  providers.clear();
  for (const provider of list) providers.set(provider.id, provider);
}

export function getProvider(kind: TransportKind): TransportProvider | undefined {
  return providers.get(kind);
}

export function allProviders(): TransportProvider[] {
  return [...providers.values()];
}
