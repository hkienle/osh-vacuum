import { beforeEach, describe, expect, it, vi } from 'vitest';
import type { FlashProgress } from '@caznic/app';
import { FakeChannel, coreModule, tauri } from './test/tauri-fakes';

vi.mock('@tauri-apps/api/core', () => coreModule());
const { nativeFlasher } = await import('./flasher');

beforeEach(() => tauri.reset());

describe('native flasher', () => {
  it('reads the bundled manifest, or null without one', async () => {
    tauri.handlers.set('flash_manifest', () => ({ version: '1.0.0', chip: 'esp32s3', layouts: [{ flashMb: 16, parts: [] }] }));
    expect(await nativeFlasher().manifest()).toMatchObject({ version: '1.0.0' });
    tauri.handlers.set('flash_manifest', () => null);
    expect(await nativeFlasher().manifest()).toBeNull();
  });

  it('flashes the chosen port and forwards progress', async () => {
    tauri.handlers.set('flash_start', (args) => {
      const { onProgress } = args as { onProgress: FakeChannel<FlashProgress> };
      onProgress.onmessage({ stage: 'write', fraction: 0.5 });
      onProgress.onmessage({ stage: 'done', fraction: 1 });
    });
    const stages: string[] = [];
    await nativeFlasher().flash({ erase: true, hint: { id: 'COM4', label: 'COM4' } }, (p) => stages.push(p.stage));
    expect(tauri.argsOf('flash_start')).toMatchObject({ port: 'COM4', erase: true });
    expect(stages).toEqual(['write', 'done']);
  });

  it('lets Rust pick the port when none was chosen, and passes its errors on', async () => {
    tauri.handlers.set('flash_start', () => {
      throw 'Several boards are connected. Unplug all but one, then try again.';
    });
    await expect(nativeFlasher().flash({ erase: false }, () => undefined)).rejects.toThrow(/Several boards/);
    expect(tauri.argsOf('flash_start')).toMatchObject({ port: null, erase: false });
  });
});
