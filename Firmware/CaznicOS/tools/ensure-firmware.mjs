#!/usr/bin/env node
// ensure-firmware.mjs – Runs before the desktop app is built, so the app carries the current firmware (PLAN §7.8).
//
// - A local ESP-IDF build (firmware/build) is there: copy-firmware.mjs copies it into the shells first, so a desktop
//   build never ships an older firmware than the one just built, nor none at all.
// - No local build, but firmware already in the desktop resources (the release workflow copies it from the firmware
//   job's artifact): kept as it is.
// - Neither: a warning. The app still builds (the desktop CI checks the app alone) and its install dialog says that
//   it has no firmware.
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const localBuild = join(root, 'firmware/build/flasher_args.json');
const bundled = join(root, 'shells/desktop/src-tauri/resources/firmware/manifest.json');

if (existsSync(localBuild)) {
  execFileSync(process.execPath, [join(root, 'tools/copy-firmware.mjs')], { stdio: 'inherit' });
} else if (existsSync(bundled)) {
  const { version } = JSON.parse(readFileSync(bundled, 'utf8'));
  console.log(`ensure-firmware: no local firmware build; the app carries firmware ${version} as found in its resources.`);
} else {
  console.warn(
    'ensure-firmware: WARNING – no firmware to bundle. This desktop app will not be able to install CaznicOS.\n' +
      '  Run "npm run firmware:build" first (or "node tools/copy-firmware.mjs --build <dir>").',
  );
}
