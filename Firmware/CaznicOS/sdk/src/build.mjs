// build.mjs – Builds a code package to its wasm module (M23 contract §2.4, proposal §1.6): generates src/cz_ports.h,
// compiles the package and the SDK runtime with clang, links with wasm-ld and compiler-rt, checks the module rules
// and writes the module's hash into driver.json. clang and lld run as WebAssembly (@yowasp/clang), loaded on the first
// build, so the same inputs give the same bytes in Node and in the desktop app's webview.
import { generatePortsHeader } from './ports.mjs';
import { SDK_FILES } from './sdk-files.mjs';
import { sha256Hex } from './sha256.mjs';
import { checkModule, EXPORT_TYPES } from './wasm-rules.mjs';

// The compiler sees the package at /pkg and the SDK at /sdk; /usr holds clang's own resources.
const PKG = '/pkg';
const SDK = '/sdk';
const OUT = '/out';
const BUILTINS = '/usr/lib/wasm32-unknown-wasip1/libclang_rt.builtins.a';

/** Compile flags of every module object (contract §2.4); the include paths follow. */
export const CFLAGS = Object.freeze([
  '--target=wasm32-unknown-unknown',
  '-mcpu=mvp',
  '-msign-ext',
  '-mmutable-globals',
  '-mnontrapping-fptoint',
  '-O2',
  '-g0',
  '-ffreestanding',
  '-nostdlib',
  '-fvisibility=hidden',
  '-Werror=date-time',
  `-ffile-prefix-map=${PKG}=.`,
]);

/** Link flags (contract §2.4). */
export const LDFLAGS = Object.freeze([
  '--no-entry',
  '--stack-first',
  '-z',
  'stack-size=16384',
  '--initial-memory=131072',
  '--max-memory=131072',
  '--strip-all',
  ...Object.keys(EXPORT_TYPES)
    .sort()
    .map((name) => `--export-if-defined=${name}`),
]);

const SDK_INCLUDES = ['-I', `${SDK}/include`, '-I', `${SDK}/include/libc`];
// The musl sources also need the stand-ins for musl's internal headers (sdk/runtime/musl/README.md).
const RUNTIME_INCLUDES = [...SDK_INCLUDES, '-I', `${SDK}/runtime/musl/compat`];
const PKG_INCLUDES = [...SDK_INCLUDES, '-I', `${PKG}/src`];

const SOURCE = /^src\/[A-Za-z0-9_.-]+\.(c|h)$/;
const DIAG = /^(.*?):(\d+):(\d+): (fatal error|error|warning|note): (.*)$/;
const DIAG_PLAIN = /^(.*?): (fatal error|error|warning|note): (.*)$/;

let toolchain = null;
let runtimeObjects = null;

/** Nested directory tree for @yowasp/clang from flat paths ("sdk/include/x.h" → {sdk: {include: {"x.h": …}}}). */
function tree(flat) {
  const root = {};
  for (const [path, data] of Object.entries(flat)) {
    const parts = path.split('/').filter(Boolean);
    let dir = root;
    for (const part of parts.slice(0, -1)) dir = dir[part] ??= {};
    dir[parts.at(-1)] = data;
  }
  return root;
}

function pick(root, path) {
  let node = root;
  for (const part of path.split('/').filter(Boolean)) node = node?.[part];
  return node;
}

function decode(chunks) {
  let n = 0;
  for (const c of chunks) n += c.length;
  const all = new Uint8Array(n);
  n = 0;
  for (const c of chunks) {
    all.set(c, n);
    n += c.length;
  }
  return new TextDecoder().decode(all);
}

/** Paths in compiler messages, as the package author knows them. */
function readablePaths(text) {
  return text
    .replaceAll(`${OUT}${PKG}/`, '')
    .replaceAll(`${OUT}${SDK}/`, 'sdk/')
    .replaceAll(`${PKG}/`, '')
    .replaceAll(`${SDK}/`, 'sdk/')
    .replace(/(src\/[A-Za-z0-9_.-]+)\.o\b/g, '$1.c')
    .replace(/(sdk\/runtime\/[A-Za-z0-9_./-]+)\.o\b/g, '$1.c');
}

/** @returns {import('../index.js').BuildDiagnostic['severity']} */
const severityOf = (word) => (word === 'fatal error' ? 'error' : word);

/**
 * Clang and wasm-ld messages as diagnostics; lines that are not messages (source excerpts, carets) are skipped.
 * @param {string} log
 * @returns {import('../index.js').BuildDiagnostic[]}
 */
export function parseDiagnostics(log) {
  const out = [];
  for (const line of log.split('\n')) {
    let m = DIAG.exec(line);
    if (m) {
      out.push({ file: m[1], line: Number(m[2]), col: Number(m[3]), severity: severityOf(m[4]), msg: m[5] });
      continue;
    }
    m = DIAG_PLAIN.exec(line);
    if (m && !m[1].includes(' ')) out.push({ file: m[1], severity: severityOf(m[2]), msg: m[3] });
  }
  return out;
}

async function loadToolchain(fetchProgress) {
  toolchain ??= import('@yowasp/clang').catch((e) => {
    toolchain = null;
    throw e;
  });
  const clang = await toolchain;
  // Fetches and compiles the toolchain once; later runs reuse it.
  await clang.runLLVM(null, {}, { fetchProgress: fetchProgress ?? (() => {}) });
  return clang;
}

/** Runs one LLVM tool on the tree; returns the tree after the run and the tool's output, also when it failed. */
async function run(clang, args, root) {
  const chunks = [];
  const sink = (bytes) => {
    if (bytes) chunks.push(bytes.slice());
  };
  try {
    const files = await clang.runLLVM(args, root, { stdout: sink, stderr: sink, decodeASCII: false });
    return { ok: true, files, text: decode(chunks) };
  } catch (e) {
    if (e instanceof clang.Exit) return { ok: false, files: e.files ?? {}, text: decode(chunks) };
    throw e;
  }
}

/**
 * Compiles sources (absolute virtual paths, sorted), one clang run each: clang can run its compiler in-process only
 * for a single input (WASI has no subprocesses). Returns the objects by source path; on errors the other sources are
 * still compiled, so all their messages come back at once.
 */
async function compile(clang, root, sources, includes) {
  const objects = new Map();
  const texts = [];
  let ok = true;
  for (const src of sources) {
    const res = await run(clang, ['clang', ...CFLAGS, ...includes, '-c', src, '-o', '/obj.o'], root);
    texts.push(res.text);
    const obj = pick(res.files, '/obj.o');
    if (res.ok && obj instanceof Uint8Array) objects.set(src, obj);
    else ok = false;
  }
  return { ok, objects, text: texts.join('') };
}

/** The SDK runtime's objects, compiled once per session (they never change within one). */
async function runtime(clang) {
  if (runtimeObjects) return { ok: true, objects: runtimeObjects, text: '' };
  const flat = {};
  for (const [path, text] of Object.entries(SDK_FILES)) flat[`${SDK}/${path}`] = text;
  const sources = Object.keys(flat)
    .filter((p) => p.startsWith(`${SDK}/runtime/`) && p.endsWith('.c'))
    .sort();
  const res = await compile(clang, tree(flat), sources, RUNTIME_INCLUDES);
  if (res.ok) runtimeObjects = res.objects;
  return res;
}

/** Offsets of the string value at `path` in a JSON text, or null; the text was parsed before, so it is valid. */
function locateString(text, path) {
  let p = 0;
  const ws = () => {
    while (p < text.length && ' \t\r\n'.includes(text[p])) p++;
  };
  const str = () => {
    const start = p++;
    while (text[p] !== '"') p += text[p] === '\\' ? 2 : 1;
    p++;
    return { start, end: p, value: JSON.parse(text.slice(start, p)) };
  };
  // Returns the span of the value at `rest` inside the value starting at p, or null; moves p past the value.
  const value = (rest) => {
    ws();
    const c = text[p];
    if (c === '"') {
      const s = str();
      return rest.length === 0 ? s : null;
    }
    if (c === '{' || c === '[') {
      p++;
      let found = null;
      let index = 0;
      for (;;) {
        ws();
        if (text[p] === '}' || text[p] === ']') {
          p++;
          return found;
        }
        let key = String(index++);
        if (c === '{') {
          key = str().value;
          ws();
          p++; // ':'
        }
        const hit = value(key === rest[0] ? rest.slice(1) : [null]);
        if (key === rest[0] && hit) found = hit;
        ws();
        if (text[p] === ',') p++;
      }
    }
    while (p < text.length && !',}] \t\r\n'.includes(text[p])) p++;
    return null;
  };
  return value(path);
}

function lineOf(text, offset) {
  return text.slice(0, offset).split('\n').length;
}

/**
 * Builds a package from its files ("driver.json", "src/*.c", "src/*.h"; others are ignored).
 * @param {Record<string, string>} files
 * @param {{fetchProgress?: (e: {totalLength: number, doneLength: number}) => void}} [options]
 * @returns {Promise<import('../index.js').DriverBuild>}
 */
export async function buildPackage(files, options = {}) {
  const t0 = performance.now();
  /** @type {import('../index.js').BuildDiagnostic[]} */
  const diagnostics = [];
  const log = [];
  const input = typeof files?.['driver.json'] === 'string' ? files['driver.json'] : '';
  const done = (extra) => ({
    ok: false,
    manifest: input,
    portsHeader: '',
    diagnostics,
    log: log.join(''),
    ms: Math.round(performance.now() - t0),
    ...extra,
  });
  const problem = (file, msg, line) => diagnostics.push({ file, ...(line ? { line } : {}), severity: 'error', msg });

  if (!input) {
    problem('driver.json', 'driver.json is missing');
    return done();
  }
  let manifest;
  try {
    manifest = JSON.parse(input);
  } catch (e) {
    problem('driver.json', `not valid JSON: ${e.message}`);
    return done();
  }
  let portsHeader;
  try {
    portsHeader = generatePortsHeader(manifest);
  } catch (e) {
    problem('driver.json', e.message);
    return done();
  }
  const hashAt = locateString(input, ['code', 'wasm_sha256']);
  if (!manifest.code || typeof manifest.code !== 'object') {
    problem('driver.json', 'there is no "code" block: add the line "code": { "abi": 1, "wasm_sha256": "" }');
  } else if (manifest.code.abi !== 1) {
    problem('driver.json', '"code.abi" must be 1', lineOf(input, input.indexOf('"code"')));
  } else if (!hashAt) {
    problem('driver.json', 'the "code" block has no "wasm_sha256": add "wasm_sha256": "" to it', lineOf(input, input.indexOf('"code"')));
  }
  const pkg = { [`${PKG}/src/cz_ports.h`]: portsHeader };
  for (const [path, text] of Object.entries(files)) {
    if (!path.startsWith('src/') || path === 'src/cz_ports.h') continue;
    if (!SOURCE.test(path)) problem(path, 'only src/<name>.c and src/<name>.h are built (no folders below src)');
    else if (typeof text !== 'string') problem(path, 'must be text');
    else pkg[`${PKG}/${path}`] = text;
  }
  const sources = Object.keys(pkg)
    .filter((p) => p.endsWith('.c'))
    .sort();
  if (sources.length === 0) problem('src', `there are no sources: add src/${manifest.id}.c`);
  if (diagnostics.length) return done({ portsHeader });

  const clang = await loadToolchain(options.fetchProgress);
  const rt = await runtime(clang);
  if (!rt.ok) {
    log.push(readablePaths(rt.text));
    diagnostics.push(...parseDiagnostics(readablePaths(rt.text)));
    problem('sdk/runtime', 'the SDK runtime did not compile');
    return done({ portsHeader });
  }
  const flat = { ...pkg };
  for (const [path, text] of Object.entries(SDK_FILES)) if (path.startsWith('include/')) flat[`${SDK}/${path}`] = text;
  const own = await compile(clang, tree(flat), sources, PKG_INCLUDES);
  log.push(readablePaths(own.text));
  diagnostics.push(...parseDiagnostics(readablePaths(own.text)));
  if (!own.ok) {
    if (!diagnostics.some((d) => d.severity === 'error')) problem('src', 'clang failed');
    return done({ portsHeader });
  }

  // Objects in sorted path order: the package's (/out/pkg/…) before the runtime's (/out/sdk/…).
  const objects = {};
  for (const [src, obj] of own.objects) objects[`${OUT}${src.replace(/\.c$/, '.o')}`] = obj;
  for (const [src, obj] of rt.objects) objects[`${OUT}${src.replace(/\.c$/, '.o')}`] = obj;
  const names = Object.keys(objects).sort();
  const out = `${OUT}/${manifest.id}.wasm`;
  const linked = await run(clang, ['wasm-ld', ...LDFLAGS, ...names, BUILTINS, '-o', out], tree(objects));
  log.push(readablePaths(linked.text));
  diagnostics.push(...parseDiagnostics(readablePaths(linked.text)));
  const wasm = pick(linked.files, out);
  if (!linked.ok || !(wasm instanceof Uint8Array)) {
    if (!diagnostics.some((d) => d.severity === 'error')) problem('wasm-ld', 'linking failed');
    return done({ portsHeader });
  }

  const rules = checkModule(wasm);
  for (const p of rules.problems) problem(`${manifest.id}.wasm`, `${p.rule}: ${p.msg}`);
  if (!rules.ok) return done({ portsHeader });
  const sha256 = await sha256Hex(wasm);
  log.push(`${manifest.id}.wasm: ${wasm.length} bytes, sha256 ${sha256}\n`);
  return {
    ok: true,
    manifest: `${input.slice(0, hashAt.start)}"${sha256}"${input.slice(hashAt.end)}`,
    portsHeader,
    wasm,
    sha256,
    diagnostics,
    log: log.join(''),
    ms: Math.round(performance.now() - t0),
  };
}
