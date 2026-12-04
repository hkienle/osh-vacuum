#!/usr/bin/env node
/**
 * Makes sure the WebAssembly simulator (sim/js/wasm/caznic-sim.{mjs,wasm}) and the display renderer
 * (sim/js/wasm/caznic-gfx.mjs) exist and are newer than their sources: the
 * firmware core with WAMR, the host port, sim/wasm, the bundled drivers and the default configuration. Rebuilds with
 * sim/wasm/build.sh when needed; `--force` always rebuilds.
 *
 * Without Emscripten an existing build is kept (with a warning when it is stale); a missing one is an error.
 */
import { execFileSync, spawnSync } from 'node:child_process';
import { existsSync, readdirSync, statSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const outputs = ['sim/js/wasm/caznic-sim.wasm', 'sim/js/wasm/caznic-gfx.mjs'].map((file) => join(root, file));
const sources = ['firmware/components/core', 'firmware/components/wamr', 'sim/port_host', 'sim/wasm', 'sim/CMakeLists.txt', 'sim/embed_assets.cmake', 'drivers', 'configs/default.json'];

/** Newest modification time below `path` (a file or a directory tree). */
function newest(path) {
  const stat = statSync(path);
  if (!stat.isDirectory()) return stat.mtimeMs;
  return readdirSync(path).reduce((max, name) => Math.max(max, newest(join(path, name))), stat.mtimeMs);
}

/** True when Emscripten's compiler runs (emcmake, which build.sh uses, ships with it). */
function hasEmscripten() {
  return spawnSync('emcc', ['--version'], { stdio: 'ignore', shell: process.platform === 'win32' }).status === 0;
}

const force = process.argv.includes('--force');
const built = Math.min(...outputs.map((file) => (existsSync(file) ? statSync(file).mtimeMs : 0)));
const stale = force || built < Math.max(...sources.map((s) => newest(join(root, s))));

if (!stale) process.exit(0);
if (!hasEmscripten()) {
  if (built) {
    console.warn('ensure-sim: the simulator build is older than the firmware sources; install Emscripten to rebuild it.');
    process.exit(0);
  }
  console.error('ensure-sim: the simulator is not built and Emscripten is missing (brew install emscripten, or emsdk).');
  process.exit(1);
}
execFileSync('bash', [join(root, 'sim/wasm/build.sh')], { stdio: 'inherit' });
