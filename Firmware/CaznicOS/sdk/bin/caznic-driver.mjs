#!/usr/bin/env node
// caznic-driver.mjs – The command line of @caznic/sdk (M23 contract §2.14): builds code packages and reads and writes
// their bundles. caznic-tool driver build spawns it.
//
//   caznic-driver build <dir> [--check] [--bundle <file>] [--json]
//       Writes src/cz_ports.h and <id>.wasm and sets code.wasm_sha256 in driver.json (only that value changes).
//       --check builds in memory and compares with the directory; it writes nothing (but the bundle, if asked for).
//   caznic-driver bundle <dir> -o <file>     packs the directory as it is into <id>.czpkg
//   caznic-driver unbundle <file> -o <dir>   unpacks a bundle into a package directory
//
// <dir> may also be the path of driver.json. Exit codes: 0 ok, 1 problems, 2 usage.
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { join, relative } from 'node:path';
import { buildPackage, packBundle, unpackBundle } from '../src/index.mjs';
import { bundleFiles, compareBuild, packageDir, readPackageDir, wasmPath } from '../src/package-dir.mjs';

const USAGE = `usage:
  caznic-driver build <dir> [--check] [--bundle <file>] [--json]
  caznic-driver bundle <dir> -o <file>
  caznic-driver unbundle <file> -o <dir>`;

class UsageError extends Error {}

/** Splits argv into positionals and options; `valued` options take the next argument. */
function parseArgs(argv, flags, valued) {
  const positional = [];
  const opts = {};
  for (let k = 0; k < argv.length; k++) {
    const a = argv[k];
    if (valued.includes(a)) {
      if (k + 1 >= argv.length) throw new UsageError(`${a} needs a value`);
      opts[a] = argv[++k];
    } else if (flags.includes(a)) opts[a] = true;
    else if (a.startsWith('-')) throw new UsageError(`unknown option ${a}`);
    else positional.push(a);
  }
  return { positional, opts };
}

function show(path) {
  const r = relative(process.cwd(), path);
  return r && !r.startsWith('..') ? r : path;
}

function printDiagnostics(diagnostics) {
  for (const d of diagnostics) {
    const at = [d.file, d.line, d.col].filter((v) => v !== undefined && v !== '').join(':');
    console.error(`${at}: ${d.severity}: ${d.msg}`);
  }
}

function writeIfChanged(path, data) {
  let old = null;
  try {
    old = readFileSync(path);
  } catch {
    // a new file
  }
  const bytes = typeof data === 'string' ? Buffer.from(data) : Buffer.from(data);
  if (old && Buffer.compare(old, bytes) === 0) return false;
  writeFileSync(path, bytes);
  return true;
}

async function cmdBuild(argv) {
  const { positional, opts } = parseArgs(argv, ['--check', '--json'], ['--bundle']);
  if (positional.length !== 1) throw new UsageError('build needs one package directory');
  const dir = packageDir(positional[0]);
  const files = readPackageDir(dir);
  const build = await buildPackage(files);
  const id = (() => {
    try {
      return JSON.parse(files['driver.json']).id;
    } catch {
      return undefined;
    }
  })();
  const problems = [];
  const written = [];
  if (build.ok && opts['--check']) {
    problems.push(...compareBuild(dir, files, build));
  } else if (build.ok) {
    if (writeIfChanged(join(dir, 'src/cz_ports.h'), build.portsHeader)) written.push('src/cz_ports.h');
    if (writeIfChanged(wasmPath(dir, files), build.wasm)) written.push(`${id}.wasm`);
    if (writeIfChanged(join(dir, 'driver.json'), build.manifest)) written.push('driver.json');
  }
  if (build.ok && problems.length === 0 && opts['--bundle']) {
    const now = { ...files, 'driver.json': build.manifest, 'src/cz_ports.h': build.portsHeader };
    writeFileSync(opts['--bundle'], await packBundle({ manifest: build.manifest, files: bundleFiles(now), wasm: build.wasm }));
    written.push(show(opts['--bundle']));
  }
  const ok = build.ok && problems.length === 0;
  if (opts['--json']) {
    const out = { ok, id, bytes: build.wasm?.length ?? 0, sha256: build.sha256 ?? null, diagnostics: build.diagnostics, problems, written, ms: build.ms };
    console.log(JSON.stringify(out, null, 2));
  } else {
    printDiagnostics(build.diagnostics);
    for (const p of problems) console.error(`${show(dir)}: ${p}`);
    if (build.ok) {
      const what = opts['--check'] ? (problems.length ? 'differs from a fresh build' : 'up to date') : written.length ? `wrote ${written.join(', ')}` : 'unchanged';
      console.log(`${id}: ${build.wasm.length} bytes, sha256 ${build.sha256}, ${(build.ms / 1000).toFixed(1)} s: ${what}`);
    } else {
      console.error(`${id ?? show(dir)}: build failed`);
    }
  }
  return ok ? 0 : 1;
}

async function cmdBundle(argv) {
  const { positional, opts } = parseArgs(argv, [], ['-o']);
  if (positional.length !== 1 || !opts['-o']) throw new UsageError('bundle needs a package directory and -o <file>');
  const dir = packageDir(positional[0]);
  const files = readPackageDir(dir);
  const wasm = wasmPath(dir, files);
  let bytes;
  try {
    bytes = new Uint8Array(readFileSync(wasm));
  } catch {
    console.error(`${show(dir)}: ${wasm ? show(wasm) : '<id>.wasm'} is missing: run caznic-driver build first`);
    return 1;
  }
  try {
    writeFileSync(opts['-o'], await packBundle({ manifest: files['driver.json'], files: bundleFiles(files), wasm: bytes }));
  } catch (e) {
    console.error(`${show(dir)}: ${e.message}`);
    return 1;
  }
  console.log(`wrote ${show(opts['-o'])}`);
  return 0;
}

async function cmdUnbundle(argv) {
  const { positional, opts } = parseArgs(argv, [], ['-o']);
  if (positional.length !== 1 || !opts['-o']) throw new UsageError('unbundle needs a bundle file and -o <dir>');
  let pkg;
  try {
    pkg = await unpackBundle(readFileSync(positional[0], 'utf8'));
  } catch (e) {
    console.error(`${show(positional[0])}: ${e.message}`);
    return 1;
  }
  const dir = opts['-o'];
  mkdirSync(join(dir, 'src'), { recursive: true });
  writeFileSync(join(dir, 'driver.json'), pkg.manifest);
  for (const [path, text] of Object.entries(pkg.files)) writeFileSync(join(dir, path), text);
  writeFileSync(join(dir, `${pkg.id}.wasm`), pkg.wasm);
  console.log(`${pkg.id}: unpacked ${Object.keys(pkg.files).length + 2} files into ${show(dir)}`);
  return 0;
}

async function main(argv) {
  const [command, ...rest] = argv;
  try {
    if (command === 'build') return await cmdBuild(rest);
    if (command === 'bundle') return await cmdBundle(rest);
    if (command === 'unbundle') return await cmdUnbundle(rest);
    if (command === '--help' || command === '-h' || command === 'help') {
      console.log(USAGE);
      return 0;
    }
    throw new UsageError(command ? `unknown command ${command}` : 'no command');
  } catch (e) {
    if (e instanceof UsageError) {
      console.error(`caznic-driver: ${e.message}\n${USAGE}`);
      return 2;
    }
    console.error(`caznic-driver: ${e.message}`);
    return 1;
  }
}

process.exitCode = await main(process.argv.slice(2));
