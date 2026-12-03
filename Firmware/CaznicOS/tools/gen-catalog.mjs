#!/usr/bin/env node
// gen-catalog.mjs – Writes the node catalog of the host build into the repository: app/src/assets/catalog.json (the
// catalog the app uses before a device is connected, same content as catalog.get) and docs/NODES.md.
//
//   node tools/gen-catalog.mjs           build caznic-tool if needed, regenerate both files
//   node tools/gen-catalog.mjs --check   fail if a generated file is out of date (CI)
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const tool = join(root, 'sim/out/host/caznic-tool');
const targets = {
  json: join(root, 'app/src/assets/catalog.json'),
  md: join(root, 'docs/NODES.md'),
};

/** Builds the host tree (incremental) so caznic-tool matches the current sources. */
function buildTool() {
  execFileSync(join(root, 'sim/run-tests.sh'), ['--build'], { stdio: ['ignore', 'ignore', 'inherit'] });
  if (!existsSync(tool)) throw new Error(`caznic-tool was not built (${tool})`);
}

function runTool(args) {
  return execFileSync(tool, args, { encoding: 'utf8', maxBuffer: 16 * 1024 * 1024 });
}

function generate() {
  const catalog = JSON.parse(runTool(['catalog']));
  return {
    json: `${JSON.stringify(catalog, null, 2)}\n`,
    md: runTool(['catalog', '--md']),
  };
}

function main() {
  const check = process.argv.includes('--check');
  buildTool();
  const fresh = generate();
  let changed = 0;
  for (const [key, path] of Object.entries(targets)) {
    const current = existsSync(path) ? readFileSync(path, 'utf8') : '';
    if (current === fresh[key]) continue;
    changed++;
    if (check) {
      console.error(`${path} is out of date; run: node tools/gen-catalog.mjs`);
    } else {
      writeFileSync(path, fresh[key]);
      console.log(`wrote ${path}`);
    }
  }
  if (changed === 0) console.log('catalog files are up to date');
  process.exit(check && changed ? 1 : 0);
}

main();
