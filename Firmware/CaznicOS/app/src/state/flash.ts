/** Progress of a firmware flashing run, shown by the flash dialog on the Connect screen and in the Device panel. */
import { create } from 'zustand';
import type { FlashProgress } from '../platform';

interface FlashState {
  running: boolean;
  progress: FlashProgress | null;
  error: string | null;
}

export const useFlash = create<FlashState>()(() => ({ running: false, progress: null, error: null }));
