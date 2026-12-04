/**
 * The firmware flash dialog and the progress of a flashing run. The dialog lives at app level, so it stays open while
 * flashing closes the USB connection and the app returns to the Connect screen.
 */
import { create } from 'zustand';
import type { FlashProgress } from '../platform';

interface FlashState {
  /** The flash dialog is open. */
  dialog: boolean;
  running: boolean;
  progress: FlashProgress | null;
  error: string | null;
}

export const useFlash = create<FlashState>()(() => ({ dialog: false, running: false, progress: null, error: null }));

export function openFlashDialog(): void {
  useFlash.setState({ dialog: true });
}
