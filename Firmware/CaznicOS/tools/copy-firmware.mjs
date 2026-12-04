#!/usr/bin/env node
// copy-firmware.mjs – Copies the ESP-IDF build output into both shells, with a manifest (PLAN §7.8):
//
//   shells/web/public/firmware/                     served with caznic.xyz and precached by the service worker
//   shells/desktop/src-tauri/resources/firmware/    embedded in the desktop app (when that shell exists)
//
// One layout per flash size (16, 8 and 4 MB, PLAN §3.6). The app and ota_data_initial.bin are the same for every size;
// each layout has its own partition table (firmware/partitions*.csv) and its own bootloader, whose header carries the
// flash size. The flashers detect the chip's flash and write the largest layout that fits.
//
//   manifest.json
//   <version>/caznicos.bin, ota_data_initial.bin
//   <version>/<n>mb/bootloader.bin, partition-table.bin
//
// The manifest lists every image of every layout with its flash offset, size and SHA-256; the flashers check the hash
// before writing anything. Every run checks the generator against the build: the layout of the build's own flash size
// must come out byte for byte as ESP-IDF's partition table and bootloader.
//
//   node tools/copy-firmware.mjs                 from firmware/build
//   node tools/copy-firmware.mjs --build <dir>   from another ESP-IDF build directory
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { MiB, imageFlashMb, imageIntact, layoutProblems, parsePartitionCsv, partitionTable, withFlashSize } from './esp-image.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const CHIP = 'esp32s3';

/** Largest first: the order the flashers try them in. */
const LAYOUTS = [
  { flashMb: 16, csv: 'firmware/partitions.csv' },
  { flashMb: 8, csv: 'firmware/partitions-8mb.csv' },
  { flashMb: 4, csv: 'firmware/partitions-4mb.csv' },
];

const TARGETS = [
  { name: 'web', dir: join(root, 'shells/web/public/firmware'), required: true },
  { name: 'desktop', dir: join(root, 'shells/desktop/src-tauri/resources/firmware'), required: false },
];

function fail(message) {
  console.error(`copy-firmware: ${message}`);
  process.exit(1);
}

function buildDir() {
  const flag = process.argv.indexOf('--build');
  return flag >= 0 && process.argv[flag + 1] ? resolve(process.argv[flag + 1]) : join(root, 'firmware/build');
}

function readJson(path) {
  return JSON.parse(readFileSync(path, 'utf8'));
}

/** The four images and their offsets, as ESP-IDF wrote them to flasher_args.json. */
function buildImages(build) {
  const argsPath = join(build, 'flasher_args.json');
  if (!existsSync(argsPath)) fail(`no firmware build in ${build} (flasher_args.json missing). Run "npm run firmware:build" first.`);
  const args = readJson(argsPath);
  const chip = args.extra_esptool_args?.chip;
  if (chip && chip !== CHIP) fail(`the build targets ${chip}; CaznicOS runs on ${CHIP}.`);
  const image = (role) => {
    const entry = args[role];
    if (!entry?.file || !entry.offset) fail(`flasher_args.json has no "${role}" image.`);
    const path = join(build, entry.file);
    if (!existsSync(path)) fail(`missing image ${path}`);
    return { offset: Number.parseInt(entry.offset, 16), bytes: readFileSync(path) };
  };
  return { bootloader: image('bootloader'), table: image('partition-table'), otadata: image('otadata'), app: image('app') };
}

/** The firmware version: the project version ESP-IDF recorded, else the repository version. */
function firmwareVersion(build) {
  const description = join(build, 'project_description.json');
  const fromBuild = existsSync(description) ? readJson(description).project_version : null;
  return fromBuild || readJson(join(root, 'package.json')).version;
}

const sha256 = (bytes) => createHash('sha256').update(bytes).digest('hex');
const mb = (bytes) => `${(bytes / MiB).toFixed(2)} MB`;

/** Checks one layout against the build and returns its partition table rows. */
function checkLayout(layout, images) {
  const rows = parsePartitionCsv(readFileSync(join(root, layout.csv), 'utf8'));
  const problems = layoutProblems(rows, layout.flashMb * MiB);
  const find = (subtype) => rows.find((r) => r.subtype === subtype);
  const otadata = find('ota');
  if (!otadata || otadata.offset !== images.otadata.offset || otadata.size !== images.otadata.bytes.length) {
    problems.push(`otadata must sit at 0x${images.otadata.offset.toString(16)} with 0x${images.otadata.bytes.length.toString(16)} bytes, as in the build`);
  }
  if (find('ota_0')?.offset !== images.app.offset) problems.push(`ota_0 must start at 0x${images.app.offset.toString(16)}, where the build puts the app`);
  for (const slot of rows.filter((r) => r.type === 'app')) {
    if (images.app.bytes.length > slot.size) problems.push(`the app (${mb(images.app.bytes.length)}) does not fit ${slot.name} (${mb(slot.size)})`);
  }
  if (problems.length) fail(`${layout.csv} (${layout.flashMb} MB):\n  - ${problems.join('\n  - ')}`);
  return rows;
}

/** Every file of every layout (path below the version folder → bytes) and the manifest that lists them. */
function assemble(images, version) {
  if (!imageIntact(images.bootloader.bytes)) fail('the bootloader of the build is damaged (its SHA-256 does not match).');
  const buildMb = imageFlashMb(images.bootloader.bytes);
  if (!LAYOUTS.some((l) => l.flashMb === buildMb)) fail(`the build is for ${buildMb} MB flash; there is no layout for that size.`);

  const files = new Map();
  const part = (name, offset, bytes) => {
    files.set(name, bytes);
    return { file: `${version}/${name}`, offset, size: bytes.length, sha256: sha256(bytes) };
  };
  const app = part('caznicos.bin', images.app.offset, images.app.bytes);
  const otadata = part('ota_data_initial.bin', images.otadata.offset, images.otadata.bytes);

  const layouts = LAYOUTS.map((layout) => {
    const table = partitionTable(checkLayout(layout, images));
    const bootloader = withFlashSize(images.bootloader.bytes, layout.flashMb);
    if (layout.flashMb === buildMb) {
      // The generator must agree with ESP-IDF where both exist; otherwise the other layouts cannot be trusted either.
      if (!table.equals(images.table.bytes)) fail(`${layout.csv} does not give the build's partition table: was the firmware built from another CSV?`);
      if (!bootloader.equals(images.bootloader.bytes)) fail('patching the bootloader to its own flash size changed it.');
    }
    const dir = `${layout.flashMb}mb`;
    return {
      flashMb: layout.flashMb,
      parts: [
        part(`${dir}/bootloader.bin`, images.bootloader.offset, bootloader),
        part(`${dir}/partition-table.bin`, images.table.offset, table),
        otadata,
        app,
      ],
    };
  });
  return { files, manifest: { version, chip: CHIP, layouts } };
}

/** Replaces the target's firmware folder with this version's images and manifest. */
function writeTarget(target, files, manifest) {
  rmSync(target.dir, { recursive: true, force: true });
  for (const [name, bytes] of files) {
    const path = join(target.dir, manifest.version, name);
    mkdirSync(dirname(path), { recursive: true });
    writeFileSync(path, bytes);
  }
  writeFileSync(join(target.dir, 'manifest.json'), JSON.stringify(manifest, null, 2) + '\n');
}

function main() {
  const build = buildDir();
  const images = buildImages(build);
  const version = firmwareVersion(build);
  const { files, manifest } = assemble(images, version);

  const smallest = Math.min(...LAYOUTS.map((l) => l.flashMb));
  const slot = Math.min(...LAYOUTS.flatMap((l) => parsePartitionCsv(readFileSync(join(root, l.csv), 'utf8')).filter((r) => r.type === 'app').map((r) => r.size)));
  console.log(`copy-firmware: app ${mb(images.app.bytes.length)}, ${Math.round((100 * images.app.bytes.length) / slot)} % of the smallest app slot (${smallest} MB layout)`);

  for (const target of TARGETS) {
    // The desktop shell is optional: skip it when its folder does not exist yet.
    if (!target.required && !existsSync(dirname(dirname(target.dir)))) continue;
    writeTarget(target, files, manifest);
    console.log(`copy-firmware: ${target.name} ← CaznicOS ${version} (${manifest.layouts.map((l) => `${l.flashMb} MB`).join(', ')} layouts)`);
  }
}

main();
