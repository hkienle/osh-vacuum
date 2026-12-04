// package-dir.mjs – A package directory on disk (Node only; not exported by index.mjs, which also runs in webviews).
// drivers/<id>/ or sdk/examples/<id>/: driver.json, src/*.c, src/*.h, <id>.wasm, optional LICENSE* and README*.
import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs';
import { basename, dirname, join } from 'node:path';
import { BUNDLE_FILE } from './bundle.mjs';

/** The package directory for a path that may also name its driver.json. */
export function packageDir(path) {
  return existsSync(path) && statSync(path).isFile() && basename(path) === 'driver.json' ? dirname(path) : path;
}

/**
 * The package's text files by relative path: driver.json plus every file a bundle may carry. Throws when there is
 * no driver.json.
 * @returns {Record<string, string>}
 */
export function readPackageDir(dir) {
  const manifest = join(dir, 'driver.json');
  if (!existsSync(manifest)) throw new Error(`${dir}: no driver.json`);
  const files = { 'driver.json': readFileSync(manifest, 'utf8') };
  for (const name of readdirSync(dir).sort()) {
    if (BUNDLE_FILE.test(name) && statSync(join(dir, name)).isFile()) files[name] = readFileSync(join(dir, name), 'utf8');
  }
  const src = join(dir, 'src');
  if (existsSync(src)) {
    for (const name of readdirSync(src).sort()) {
      const path = `src/${name}`;
      if (BUNDLE_FILE.test(path) && statSync(join(src, name)).isFile()) files[path] = readFileSync(join(src, name), 'utf8');
    }
  }
  return files;
}

/**
 * The files a bundle carries: all but driver.json.
 * @param {Record<string, string>} files
 * @returns {Record<string, string>}
 */
export function bundleFiles(files) {
  /** @type {Record<string, string>} */
  const out = {};
  for (const [path, text] of Object.entries(files)) if (path !== 'driver.json' && BUNDLE_FILE.test(path)) out[path] = text;
  return out;
}

/** The module file of a package directory, by the manifest's id (null when the manifest has none). */
export function wasmPath(dir, files) {
  try {
    const id = JSON.parse(files['driver.json']).id;
    return typeof id === 'string' ? join(dir, `${id}.wasm`) : null;
  } catch {
    return null;
  }
}

/**
 * What differs between a package directory and a fresh build of it (the build --check of caznic-driver and
 * tools/check-drivers.mjs): the generated header, the module bytes and the hash in driver.json.
 * @returns {string[]} one message per difference
 */
export function compareBuild(dir, files, build) {
  const out = [];
  if (files['src/cz_ports.h'] !== build.portsHeader) out.push('src/cz_ports.h differs from driver.json: run caznic-driver build');
  const wasm = wasmPath(dir, files);
  if (!wasm || !existsSync(wasm)) out.push(`${wasm ? basename(wasm) : '<id>.wasm'} is missing: run caznic-driver build`);
  else if (Buffer.compare(readFileSync(wasm), Buffer.from(build.wasm)) !== 0) {
    out.push(`${basename(wasm)} differs from a fresh build (not reproducible, or the sources changed): run caznic-driver build`);
  }
  if (files['driver.json'] !== build.manifest) out.push(`driver.json: code.wasm_sha256 is not ${build.sha256}`);
  return out;
}
