/**
 * What the Connect screen shows (PLAN §9.5): the first choice (New device or Configure), connecting to a device that
 * runs CaznicOS, or the guided setup of a new board. The setup stays on screen after its first connection, until its
 * last step: the AppFrame shows the tabs only once `view` is no longer 'setup'.
 */
import { create } from 'zustand';
import { useStore } from './store';
import type { TransportKind } from '../platform';

export type ConnectView = 'start' | 'configure' | 'setup';

/** The steps of the guided setup, in order. */
export const SETUP_STEPS = ['plug', 'install', 'restart', 'connect', 'settings', 'done'] as const;
export type SetupStep = (typeof SETUP_STEPS)[number];

/** One connection attempt, kept so "Try again" can repeat it. */
export interface ConnectAttempt {
  transport: TransportKind;
  device?: string;
  /** What the person clicked ("Caznic-44A6"); null when the system chooser picks. */
  label: string | null;
}

interface ConnectFlowState {
  view: ConnectView;
  setupStep: SetupStep;
  /** Setup, desktop: the USB port to flash and to connect to afterwards. */
  port: string;
  /** Setup: wipe the whole flash (the default for a new board) or keep stored data. */
  erase: boolean;
  attempt: ConnectAttempt | null;
  /** The last handshake step seen, kept after a failure so the error can say where it stopped. */
  lastStep: string | null;
}

const initial: ConnectFlowState = { view: 'start', setupStep: 'plug', port: '', erase: true, attempt: null, lastStep: null };

export const useConnectFlow = create<ConnectFlowState>()(() => initial);

export function showView(view: ConnectView): void {
  useConnectFlow.setState(view === 'setup' ? { view, setupStep: 'plug', erase: true } : { view });
}

export function setSetupStep(setupStep: SetupStep): void {
  useConnectFlow.setState({ setupStep });
}

// Every connection step is remembered, so a failure can say "while loading the configurations".
useStore.subscribe((st, prev) => {
  const step = st.connection.step;
  if (step && step !== prev.connection.step) useConnectFlow.setState({ lastStep: step });
});
