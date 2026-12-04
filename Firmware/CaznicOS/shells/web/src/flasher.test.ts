import { createHash } from 'node:crypto';
import { beforeEach, describe, expect, it, vi } from 'vitest';
import type { FlashProgress } from '@caznic/app';
import { NO_PSRAM, pickLayout, webFlasher } from './flasher';
import { stubBrowser } from './test/browser-fakes';

/** A scripted esptool-js: an ESP32-S3 with 16 MB flash and 8 MB PSRAM (N16R8) unless a test says otherwise. */
const esp = vi.hoisted(() => {
  const loader = {
    main: vi.fn(async () => 'ESP32-S3 (QFN56) (revision v0.2)'),
    chip: { getChipFeatures: vi.fn(async (): Promise<string[]> => ['Wi-Fi', 'BLE', 'Embedded PSRAM 8MB (AP_3v3)']) },
    detectFlashSize: vi.fn(async () => '16MB'),
    flashSizeBytes: vi.fn((size: string) => Number.parseInt(size, 10) * 1024 * 1024),
    eraseFlash: vi.fn(async () => undefined),
    // Like esptool-js with compress: each file is deflated first, and progress counts the deflated bytes.
    writeFlash: vi.fn(async (opts: { fileArray: { data: Uint8Array }[]; reportProgress(i: number, written: number, total: number): void }) => {
      opts.fileArray.forEach((file, i) => {
        const deflated = Math.ceil(file.data.length / 2);
        for (const sent of [0, deflated / 2, deflated]) opts.reportProgress(i, sent, deflated);
      });
    }),
    after: vi.fn(async () => undefined),
  };
  const transport = { disconnect: vi.fn(async () => undefined) };
  return { loader, transport };
});

vi.mock('esptool-js', () => ({
  ESPLoader: vi.fn(function ESPLoader() {
    return esp.loader;
  }),
  Transport: vi.fn(function Transport() {
    return esp.transport;
  }),
}));

/** Two layouts as copy-firmware.mjs writes them: a bootloader each, one shared app. */
const IMAGES: Record<string, Uint8Array<ArrayBuffer>> = {
  '1.0.0/16mb/bootloader.bin': new Uint8Array([1, 2, 3]),
  '1.0.0/8mb/bootloader.bin': new Uint8Array([1, 2, 8]),
  '1.0.0/caznicos.bin': new Uint8Array([4, 5, 6, 7]),
};

const sha256 = (data: Uint8Array) => createHash('sha256').update(data).digest('hex');

function manifest(overrides: Record<string, string> = {}) {
  const part = (file: string, offset: number) => ({ file, offset, sha256: overrides[file] ?? sha256(IMAGES[file]!) });
  return {
    version: '1.0.0',
    chip: 'esp32s3',
    layouts: [
      { flashMb: 16, parts: [part('1.0.0/16mb/bootloader.bin', 0x0), part('1.0.0/caznicos.bin', 0x20000)] },
      { flashMb: 8, parts: [part('1.0.0/8mb/bootloader.bin', 0x0), part('1.0.0/caznicos.bin', 0x20000)] },
    ],
  };
}

const written = () => esp.loader.writeFlash.mock.calls[0]![0].fileArray as { address: number; data: Uint8Array }[];

/** Serves the manifest and images like the static site does. */
function serveFirmware(body: object | null) {
  vi.stubGlobal(
    'fetch',
    vi.fn(async (url: string) => {
      if (url === 'firmware/manifest.json') return body ? Response.json(body) : new Response('', { status: 404 });
      const image = IMAGES[url.replace(/^firmware\//, '')];
      return image ? new Response(image) : new Response('', { status: 404 });
    }),
  );
}

async function flash(erase = false) {
  const stages: FlashProgress['stage'][] = [];
  const messages: string[] = [];
  const writing: number[] = [];
  await webFlasher().flash({ erase }, (p) => {
    stages.push(p.stage);
    if (p.message) messages.push(p.message);
    if (p.stage === 'write') writing.push(p.fraction);
  });
  return Object.assign(stages, { messages, writing });
}

beforeEach(() => {
  vi.clearAllMocks();
  stubBrowser({ serial: { requestPort: vi.fn(async () => ({})) } });
  serveFirmware(manifest());
});

describe('browser flasher', () => {
  it('writes every image of the 16 MB layout at its offset, then resets', async () => {
    const stages = await flash();
    expect(written().map((f) => f.address)).toEqual([0x0, 0x20000]);
    expect(written()[0]!.data).toEqual(IMAGES['1.0.0/16mb/bootloader.bin']);
    expect(written()[1]!.data).toEqual(IMAGES['1.0.0/caznicos.bin']);
    expect(esp.loader.writeFlash.mock.calls[0]![0]).toMatchObject({ flashMode: 'keep', flashFreq: 'keep', flashSize: 'keep' });
    expect(esp.loader.eraseFlash).not.toHaveBeenCalled();
    expect(esp.loader.after).toHaveBeenCalledWith('hard_reset');
    expect(stages[0]).toBe('connect');
    expect(stages.at(-1)).toBe('done');
    expect(esp.transport.disconnect).toHaveBeenCalled();
  });

  it('erases the whole chip first when asked', async () => {
    const stages = await flash(true);
    expect(esp.loader.eraseFlash).toHaveBeenCalled();
    expect(stages.indexOf('erase')).toBeLessThan(stages.indexOf('write'));
  });

  it('moves the progress evenly to the end, by each file’s share of its deflated bytes', async () => {
    const stages = await flash();
    // Bootloader 3 bytes, app 4 bytes: half of each file counts by its real size.
    expect(stages.writing).toEqual([0, 1.5 / 7, 3 / 7, 3 / 7, 5 / 7, 1]);
  });

  it.each([
    ['N8, no PSRAM', ['Wi-Fi', 'BLE', 'Embedded Flash 8MB (GD)']],
    ['N8R2, 2 MB quad PSRAM', ['Wi-Fi', 'BLE', 'Embedded PSRAM 2MB (AP_3v3)']],
    ['an unknown PSRAM', ['Wi-Fi', 'BLE', 'Unknown Embedded PSRAM (AP_1v8)']],
  ])('refuses %s before writing anything', async (_board, features) => {
    esp.loader.chip.getChipFeatures.mockResolvedValueOnce(features);
    await expect(flash()).rejects.toThrow(NO_PSRAM);
    expect(NO_PSRAM).toMatch(/8 MB of octal PSRAM, such as N8R8 or N16R8/);
    expect(esp.loader.writeFlash).not.toHaveBeenCalled();
    expect(esp.loader.eraseFlash).not.toHaveBeenCalled();
    expect(esp.transport.disconnect).toHaveBeenCalled();
  });

  it('refuses a chip whose PSRAM cannot be read', async () => {
    esp.loader.chip.getChipFeatures.mockRejectedValueOnce(new Error('read_reg failed'));
    await expect(flash()).rejects.toThrow(/PSRAM size of this chip could not be read/);
    expect(esp.loader.writeFlash).not.toHaveBeenCalled();
  });

  it('refuses a chip that is not an ESP32-S3 and lets go of the port', async () => {
    esp.loader.main.mockResolvedValueOnce('ESP32-C3 (QFN32)');
    await expect(flash()).rejects.toThrow(/needs an ESP32-S3/);
    expect(esp.loader.writeFlash).not.toHaveBeenCalled();
    expect(esp.transport.disconnect).toHaveBeenCalled();
  });

  it('writes the 8 MB layout to an 8 MB chip and says so', async () => {
    esp.loader.detectFlashSize.mockResolvedValueOnce('8MB');
    const stages = await flash();
    expect(written()[0]!.data).toEqual(IMAGES['1.0.0/8mb/bootloader.bin']);
    expect(written()[1]!.data).toEqual(IMAGES['1.0.0/caznicos.bin']);
    expect(stages.messages).toContain('8 MB flash');
  });

  it('writes the largest layout to a larger chip', async () => {
    esp.loader.detectFlashSize.mockResolvedValueOnce('32MB');
    const stages = await flash();
    expect(written()[0]!.data).toEqual(IMAGES['1.0.0/16mb/bootloader.bin']);
    expect(stages.messages).toContain('32 MB flash, CaznicOS uses 16 MB');
  });

  it('refuses a chip smaller than the smallest layout', async () => {
    esp.loader.detectFlashSize.mockResolvedValueOnce('4MB');
    await expect(flash()).rejects.toThrow(/has 4 MB flash. CaznicOS needs at least 8 MB/);
    expect(esp.loader.writeFlash).not.toHaveBeenCalled();
  });

  it('refuses a chip whose flash size cannot be read', async () => {
    esp.loader.detectFlashSize.mockResolvedValueOnce(undefined as unknown as string);
    await expect(flash()).rejects.toThrow(/could not be read/);
    expect(esp.loader.writeFlash).not.toHaveBeenCalled();
  });

  it('asks for the port before loading anything, while the click still counts', async () => {
    const order: string[] = [];
    stubBrowser({ serial: { requestPort: vi.fn(async () => (order.push('port'), {})) } });
    const fetch = globalThis.fetch;
    vi.stubGlobal('fetch', (url: string) => (order.push('fetch'), fetch(url)));
    await flash();
    expect(order[0]).toBe('port');
  });

  it('refuses a damaged image of any layout before touching the chip', async () => {
    serveFirmware(manifest({ '1.0.0/8mb/bootloader.bin': '00'.repeat(32) }));
    await expect(flash()).rejects.toThrow(/damaged/);
    expect(esp.loader.main).not.toHaveBeenCalled();
  });

  it('refuses an image without a checksum', async () => {
    const body = manifest();
    delete (body.layouts[0]!.parts[0] as { sha256?: string }).sha256;
    serveFirmware(body);
    await expect(flash()).rejects.toThrow(/no checksum/);
    expect(esp.loader.main).not.toHaveBeenCalled();
  });

  it('reports when no firmware is bundled', async () => {
    serveFirmware(null);
    const flasher = webFlasher();
    expect(await flasher.manifest()).toBeNull();
    await expect(flasher.flash({ erase: false }, () => undefined)).rejects.toThrow(/No firmware/);
  });

  it('treats a manifest without layouts as no firmware', async () => {
    serveFirmware({ version: '0.9.0', chip: 'esp32s3', parts: [] });
    expect(await webFlasher().manifest()).toBeNull();
  });
});

describe('layout choice', () => {
  const layouts = [16, 8, 4].map((flashMb) => ({ flashMb, parts: [] }));
  const MB = 1024 * 1024;

  it('takes the largest layout that fits', () => {
    expect(pickLayout(layouts, 16 * MB).flashMb).toBe(16);
    expect(pickLayout(layouts, 32 * MB).flashMb).toBe(16);
    expect(pickLayout(layouts, 8 * MB).flashMb).toBe(8);
    expect(pickLayout(layouts, 4 * MB).flashMb).toBe(4);
    expect(pickLayout([...layouts].reverse(), 12 * MB).flashMb).toBe(8);
  });

  it('refuses less than the smallest', () => {
    expect(() => pickLayout(layouts, 2 * MB)).toThrow(/has 2 MB flash. CaznicOS needs at least 4 MB/);
  });
});
