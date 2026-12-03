#!/usr/bin/env node
// copy-firmware.mjs – Copies the ESP-IDF build output into both shells, with a manifest (PLAN §7.8):
//
//   shells/web/public/firmware/                     served with caznic.xyz and precached by the service worker
//   shells/desktop/src-tauri/resources/firmware/    embedded in the desktop app (when that shell exists)
//
// Layout of each target: manifest.json next to a folder per version with the images. The manifest lists every image
// with its flash offset, size and SHA-256; the flashers check the hash before writing anything.
//
//   node tools/copy-firmware.mjs                 from firmware/build
//   node tools/copy-firmware.mjs --build <dir>   from another ESP-IDF build directory
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { basename, dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const CHIP = 'esp32s3';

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

/** The images to flash and their offsets, as ESP-IDF wrote them to flasher_args.json. */
function flashFiles(build) {
  const argsPath = join(build, 'flasher_args.json');
  if (!existsSync(argsPath)) fail(`no firmware build in ${build} (flasher_args.json missing). Run "npm run firmware:build" first.`);
  const args = readJson(argsPath);
  const chip = args.extra_esptool_args?.chip;
  if (chip && chip !== CHIP) fail(`the build targets ${chip}; CaznicOS runs on ${CHIP}.`);
  return Object.entries(args.flash_files ?? {})
    .map(([offset, file]) => ({ offset: Number.parseInt(offset, 16), path: join(build, file) }))
    .sort((a, b) => a.offset - b.offset);
}

/** The firmware version: the project version ESP-IDF recorded, else the repository version. */
function firmwareVersion(build) {
  const description = join(build, 'project_description.json');
  const fromBuild = existsSync(description) ? readJson(description).project_version : null;
  return fromBuild || readJson(join(root, 'package.json')).version;
}

function describePart(part, version) {
  if (!existsSync(part.path)) fail(`missing image ${part.path}`);
  const bytes = readFileSync(part.path);
  return {
    file: `${version}/${basename(part.path)}`,
    offset: part.offset,
    size: bytes.length,
    sha256: createHash('sha256').update(bytes).digest('hex'),
  };
}

/** Replaces the target's firmware folder with this version's images and manifest. */
function writeTarget(target, parts, manifest) {
  rmSync(target.dir, { recursive: true, force: true });
  mkdirSync(join(target.dir, manifest.version), { recursive: true });
  parts.forEach((part, i) => copyFileSync(part.path, join(target.dir, manifest.parts[i].file)));
  writeFileSync(join(target.dir, 'manifest.json'), JSON.stringify(manifest, null, 2) + '\n');
}

function main() {
  const build = buildDir();
  const parts = flashFiles(build);
  if (parts.length === 0) fail('flasher_args.json lists no images.');
  const version = firmwareVersion(build);
  const manifest = { version, chip: CHIP, parts: parts.map((p) => describePart(p, version)) };

  for (const target of TARGETS) {
    // The desktop shell is optional: skip it when its folder does not exist yet.
    if (!target.required && !existsSync(dirname(dirname(target.dir)))) continue;
    writeTarget(target, parts, manifest);
    console.log(`copy-firmware: ${target.name} ← CaznicOS ${version} (${manifest.parts.length} images)`);
  }
}

main();
