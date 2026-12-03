/**
 * Native flashing (PLAN §8.6): the Rust side checks and writes the firmware bundled with the app; progress comes back
 * on an IPC channel in the same shape the web flasher reports.
 */
import { Channel } from '@tauri-apps/api/core';
import type { FirmwareManifest, Flasher, FlashProgress } from '@caznic/app';
import { call } from './ipc';

export function nativeFlasher(): Flasher {
  return {
    availability: () => ({ ok: true }),
    manifest: () => call<FirmwareManifest | null>('flash_manifest'),
    async flash({ erase, hint }, onProgress) {
      const progress = new Channel<FlashProgress>();
      progress.onmessage = onProgress;
      await call('flash_start', { port: hint?.id ?? null, erase, onProgress: progress });
    },
  };
}
