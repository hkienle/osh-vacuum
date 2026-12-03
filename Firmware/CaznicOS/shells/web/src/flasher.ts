/**
 * Browser flashing with esptool-js over Web Serial (PLAN §7.8). The site serves firmware/manifest.json and the images
 * under firmware/<version>/ (copied there by tools/copy-firmware.mjs); each image is checked against its SHA-256.
 *
 * Only an ESP32-S3 with at least 16 MB flash is accepted. "Update" writes the images and keeps the storage partition;
 * "Erase everything" wipes the chip first.
 */
import type { ESPLoader, IEspLoaderTerminal } from 'esptool-js';
import type { Availability, FirmwareManifest, Flasher, FlashProgress } from '@caznic/app';

const MANIFEST_URL = 'firmware/manifest.json';
const FLASH_BAUD = 921600;
const MIN_FLASH_BYTES = 16 * 1024 * 1024;

const quietTerminal: IEspLoaderTerminal = { clean() {}, write() {}, writeLine() {} };

export function webFlasher(): Flasher {
  let manifestCache: Promise<FirmwareManifest | null> | null = null;

  const manifest = () =>
    (manifestCache ??= fetch(MANIFEST_URL)
      .then((r) => (r.ok ? (r.json() as Promise<FirmwareManifest>) : null))
      .catch(() => null));

  return {
    availability(): Availability {
      if (!('serial' in navigator)) return { ok: false, reason: 'This browser has no Web Serial (use Chrome, Edge or the desktop app)' };
      return { ok: true };
    },
    manifest,
    async flash({ erase }, onProgress) {
      // The chooser needs the click that started this: ask for the port before anything that waits on the network.
      const port = await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x303a }] });
      const progress = (stage: FlashProgress['stage'], fraction: number, message?: string) =>
        onProgress({ stage, fraction, ...(message ? { message } : {}) });

      progress('connect', 0, 'Loading the firmware');
      const info = await manifest();
      if (!info) throw new Error('No firmware is bundled with this site');
      const images = await Promise.all(info.parts.map(async (part) => ({ address: part.offset, data: await fetchImage(part) })));
      // esptool-js carries the flasher stubs of every chip; it is loaded only when someone flashes.
      const esptool = await import('esptool-js');
      const transport = new esptool.Transport(port, false);
      try {
        const loader = new esptool.ESPLoader({ transport, baudrate: FLASH_BAUD, terminal: quietTerminal });
        progress('detect', 0);
        const chip = await loader.main();
        if (!/ESP32-S3/i.test(chip)) throw new Error(`This is a ${chip}. CaznicOS needs an ESP32-S3.`);
        const size = await loader.detectFlashSize();
        // An unknown size is refused too: writing a 16 MB layout to a smaller chip would corrupt it.
        if (!size) throw new Error('The flash size of this chip could not be read. CaznicOS needs 16 MB.');
        if (loader.flashSizeBytes(size as Parameters<ESPLoader['flashSizeBytes']>[0]) < MIN_FLASH_BYTES) throw new Error(`The chip has ${size} flash. CaznicOS needs 16 MB.`);

        if (erase) {
          progress('erase', 0, 'This takes up to a minute');
          await loader.eraseFlash();
        }
        const total = images.reduce((sum, img) => sum + img.data.length, 0);
        const done = images.map(() => 0);
        await loader.writeFlash({
          fileArray: images,
          flashMode: 'keep',
          flashFreq: 'keep',
          flashSize: 'keep',
          eraseAll: false,
          compress: true,
          reportProgress: (index, written) => {
            done[index] = written;
            progress('write', done.reduce((a, b) => a + b, 0) / total);
          },
        });
        progress('reset', 0);
        await loader.after('hard_reset');
        progress('done', 1);
      } finally {
        await transport.disconnect().catch(() => undefined);
      }
    },
  };
}

/** Downloads one image and checks it against the manifest, so a damaged or stale file is never written. */
async function fetchImage(part: FirmwareManifest['parts'][number]): Promise<Uint8Array> {
  const response = await fetch(`firmware/${part.file}`);
  if (!response.ok) throw new Error(`Missing firmware file ${part.file}`);
  const data = new Uint8Array(await response.arrayBuffer());
  if (!part.sha256) throw new Error(`The manifest has no checksum for ${part.file}. Reload the page and try again.`);
  if ((await sha256Hex(data)) !== part.sha256.toLowerCase()) throw new Error(`The firmware file ${part.file} is damaged. Reload the page and try again.`);
  return data;
}

async function sha256Hex(data: Uint8Array): Promise<string> {
  const digest = await crypto.subtle.digest('SHA-256', data as Uint8Array<ArrayBuffer>);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}
