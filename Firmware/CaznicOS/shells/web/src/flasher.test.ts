import { createHash } from 'node:crypto';
import { beforeEach, describe, expect, it, vi } from 'vitest';
import type { FlashProgress } from '@caznic/app';
import { webFlasher } from './flasher';
import { stubBrowser } from './test/browser-fakes';

/** A scripted esptool-js: an ESP32-S3 with 16 MB unless a test says otherwise. */
const esp = vi.hoisted(() => {
  const loader = {
    main: vi.fn(async () => 'ESP32-S3 (QFN56) (revision v0.2)'),
    detectFlashSize: vi.fn(async () => '16MB'),
    flashSizeBytes: vi.fn((size: string) => Number.parseInt(size, 10) * 1024 * 1024),
    eraseFlash: vi.fn(async () => undefined),
    writeFlash: vi.fn(async (opts: { fileArray: { data: Uint8Array }[]; reportProgress(i: number, written: number, total: number): void }) => {
      opts.fileArray.forEach((file, i) => opts.reportProgress(i, file.data.length, file.data.length));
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

const IMAGES: Record<string, Uint8Array<ArrayBuffer>> = {
  '1.0.0/bootloader.bin': new Uint8Array([1, 2, 3]),
  '1.0.0/caznicos.bin': new Uint8Array([4, 5, 6, 7]),
};

const sha256 = (data: Uint8Array) => createHash('sha256').update(data).digest('hex');

function manifest(overrides: Record<string, string> = {}) {
  return {
    version: '1.0.0',
    chip: 'esp32s3',
    parts: [
      { file: '1.0.0/bootloader.bin', offset: 0x0, sha256: overrides['1.0.0/bootloader.bin'] ?? sha256(IMAGES['1.0.0/bootloader.bin']!) },
      { file: '1.0.0/caznicos.bin', offset: 0x20000, sha256: sha256(IMAGES['1.0.0/caznicos.bin']!) },
    ],
  };
}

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
  await webFlasher().flash({ erase }, (p) => stages.push(p.stage));
  return stages;
}

beforeEach(() => {
  vi.clearAllMocks();
  stubBrowser({ serial: { requestPort: vi.fn(async () => ({})) } });
  serveFirmware(manifest());
});

describe('browser flasher', () => {
  it('writes every image at its offset, then resets', async () => {
    const stages = await flash();
    const written = esp.loader.writeFlash.mock.calls[0]![0].fileArray as { address: number; data: Uint8Array }[];
    expect(written.map((f) => f.address)).toEqual([0x0, 0x20000]);
    expect(written[1]!.data).toEqual(IMAGES['1.0.0/caznicos.bin']);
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

  it('refuses a chip that is not an ESP32-S3 and lets go of the port', async () => {
    esp.loader.main.mockResolvedValueOnce('ESP32-C3 (QFN32)');
    await expect(flash()).rejects.toThrow(/needs an ESP32-S3/);
    expect(esp.loader.writeFlash).not.toHaveBeenCalled();
    expect(esp.transport.disconnect).toHaveBeenCalled();
  });

  it('refuses less than 16 MB of flash', async () => {
    esp.loader.detectFlashSize.mockResolvedValueOnce('4MB');
    await expect(flash()).rejects.toThrow(/needs 16 MB/);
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

  it('refuses a damaged image before touching the chip', async () => {
    serveFirmware(manifest({ '1.0.0/bootloader.bin': '00'.repeat(32) }));
    await expect(flash()).rejects.toThrow(/damaged/);
    expect(esp.loader.main).not.toHaveBeenCalled();
  });

  it('refuses an image without a checksum', async () => {
    const body = manifest();
    delete (body.parts[0] as { sha256?: string }).sha256;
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
});
