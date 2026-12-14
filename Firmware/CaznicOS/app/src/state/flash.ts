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
  /** The guided setup shows the run itself, so the dialog stays closed while it is open. */
  inline: boolean;
}

export const useFlash = create<FlashState>()(() => ({ dialog: false, running: false, progress: null, error: null, inline: false }));

export function openFlashDialog(): void {
  useFlash.setState({ dialog: true });
}
