/**
 * Browser flashing with esptool-js over Web Serial (PLAN §7.8). The site serves firmware/manifest.json and the images
 * under firmware/<version>/ (copied there by tools/copy-firmware.mjs); each image is checked against its SHA-256.
 *
 * Only an ESP32-S3 with 8 MB of PSRAM is accepted. The manifest has one layout per flash size (16, 8 and 4 MB,
 * PLAN §3.6): the flasher writes the largest that fits the flash it detects, and refuses a smaller chip or one whose
 * size it cannot read.
 * "Update" writes the images and keeps the storage partition; "Erase everything" wipes the chip first.
 */
import type { ESPLoader, IEspLoaderTerminal } from 'esptool-js';
import type { Availability, FirmwareLayout, FirmwareManifest, FirmwarePart, Flasher, FlashProgress } from '@caznic/app';

const MANIFEST_URL = 'firmware/manifest.json';
const FLASH_BAUD = 921600;
const MiB = 1024 * 1024;

const quietTerminal: IEspLoaderTerminal = { clean() {}, write() {}, writeLine() {} };

export function webFlasher(): Flasher {
  let manifestCache: Promise<FirmwareManifest | null> | null = null;

  const manifest = () =>
    (manifestCache ??= fetch(MANIFEST_URL)
      .then((r) => (r.ok ? (r.json() as Promise<FirmwareManifest>) : null))
      // A manifest without layouts comes from an older copy-firmware.mjs: no firmware this flasher can write.
      .then((m) => (m && Array.isArray(m.layouts) && m.layouts.length > 0 ? m : null))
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
      // Every image of every layout is loaded and checked before the chip is touched; the layout is picked after.
      const images = await fetchImages(info);
      // esptool-js carries the flasher stubs of every chip; it is loaded only when someone flashes.
      const esptool = await import('esptool-js');
      const transport = new esptool.Transport(port, false);
      try {
        const loader = new esptool.ESPLoader({ transport, baudrate: FLASH_BAUD, terminal: quietTerminal });
        progress('detect', 0);
        const chip = await loader.main();
        if (!/ESP32-S3/i.test(chip)) throw new Error(`This is a ${chip}. CaznicOS needs an ESP32-S3.`);
        await checkPsram(loader);
        const size = await loader.detectFlashSize();
        // An unknown size is refused too: a layout larger than the chip would not boot.
        if (!size) throw new Error('The flash size of this chip could not be read, so CaznicOS cannot pick its layout.');
        const flashBytes = loader.flashSizeBytes(size as Parameters<ESPLoader['flashSizeBytes']>[0]);
        const layout = pickLayout(info.layouts, flashBytes);
        const note = flashNote(flashBytes, layout);
        progress('detect', 1, note);

        if (erase) {
          progress('erase', 0, `${note}. This takes up to a minute`);
          await loader.eraseFlash();
        }
        const files = layout.parts.map((part) => ({ address: part.offset, data: images.get(part.file)! }));
        const sizes = files.map((file) => file.data.length);
        const total = sizes.reduce((a, b) => a + b, 0);
        // With compress, esptool-js counts the deflated bytes of each file: its share of the file, weighted by the
        // file's real size, is what moves the bar evenly.
        const done = files.map(() => 0);
        await loader.writeFlash({
          fileArray: files,
          flashMode: 'keep',
          flashFreq: 'keep',
          flashSize: 'keep',
          eraseAll: false,
          compress: true,
          reportProgress: (index, written, size) => {
            done[index] = size > 0 ? Math.min(written / size, 1) : 1;
            progress('write', done.reduce((sum, part, i) => sum + part * sizes[i]!, 0) / total, note);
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

/**
 * The firmware needs 8 MB of octal PSRAM (PLAN §3.6) and stops at boot without it. esptool-js reads the PSRAM in the
 * chip's package from eFuse ("Embedded PSRAM 8MB" for R8 modules); PSRAM outside the package is not recorded there and
 * counts as none.
 */
async function checkPsram(loader: ESPLoader): Promise<void> {
  const features = await loader.chip.getChipFeatures(loader).catch(() => {
    throw new Error('The PSRAM size of this chip could not be read, so CaznicOS cannot check it.');
  });
  if (!features.some((feature) => /^Embedded PSRAM 8MB\b/.test(feature))) throw new Error(NO_PSRAM);
}

export const NO_PSRAM = 'This board has no 8 MB PSRAM. CaznicOS needs an ESP32-S3 module with 8 MB of octal PSRAM, such as N8R8 or N16R8.';

/** The largest layout that fits `flashBytes` of flash. */
export function pickLayout(layouts: FirmwareLayout[], flashBytes: number): FirmwareLayout {
  const fits = layouts.filter((l) => l.flashMb * MiB <= flashBytes).sort((a, b) => b.flashMb - a.flashMb);
  if (fits[0]) return fits[0];
  const smallest = Math.min(...layouts.map((l) => l.flashMb));
  throw new Error(`The chip has ${megabytes(flashBytes)} MB flash. CaznicOS needs at least ${smallest} MB.`);
}

function flashNote(flashBytes: number, layout: FirmwareLayout): string {
  const mb = megabytes(flashBytes);
  return layout.flashMb < flashBytes / MiB ? `${mb} MB flash, CaznicOS uses ${layout.flashMb} MB` : `${mb} MB flash`;
}

const megabytes = (bytes: number) => Number((bytes / MiB).toFixed(2));

/** Every image the manifest names (shared images once), each checked. */
async function fetchImages(info: FirmwareManifest): Promise<Map<string, Uint8Array>> {
  const parts = new Map(info.layouts.flatMap((layout) => layout.parts).map((part) => [part.file, part]));
  const loaded = await Promise.all([...parts.values()].map(async (part) => [part.file, await fetchImage(part)] as const));
  return new Map(loaded);
}

/** Downloads one image and checks it against the manifest, so a damaged or stale file is never written. */
async function fetchImage(part: FirmwarePart): Promise<Uint8Array> {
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
