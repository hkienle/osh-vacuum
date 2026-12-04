// bundle.mjs – The package bundle <id>.czpkg (M23 contract §2.6): manifest text, sources and licence files, and the
// module as Base64, in one JSON file that the app imports, exports and sends to the device. The app has its own reader
// and writer of the same format (app/src/device/package.ts); both enforce the rules below.
import { sha256Hex } from './sha256.mjs';
import { WASM_MAX } from './wasm-rules.mjs';

export const BUNDLE_FILE = /^(src\/[A-Za-z0-9_.-]+\.(c|h)|LICENSE[A-Za-z0-9_.-]*|README[A-Za-z0-9_.-]*)$/;
export const BUNDLE_FILES_MAX = 64;
export const BUNDLE_TEXT_MAX = 512 * 1024;
export const MANIFEST_MAX = 16384;
const ID = /^[a-z][a-z0-9_]{1,23}$/;
const HEX64 = /^[0-9a-f]{64}$/;

const utf8 = new TextEncoder();

function toBase64(bytes) {
  let s = '';
  for (let k = 0; k < bytes.length; k += 0x8000) s += String.fromCharCode(...bytes.subarray(k, k + 0x8000));
  return btoa(s);
}

function fromBase64(text) {
  if (typeof text !== 'string' || !/^[A-Za-z0-9+/]*={0,2}$/.test(text) || text.length % 4) {
    throw new Error('"wasm" is not Base64');
  }
  const s = atob(text);
  const out = new Uint8Array(s.length);
  for (let k = 0; k < s.length; k++) out[k] = s.charCodeAt(k);
  return out;
}

/** Throws with the first broken rule; returns the parsed manifest. */
async function checkParts(id, manifest, files, wasm, sha256) {
  if (typeof id !== 'string' || !ID.test(id)) throw new Error('"id" must match [a-z][a-z0-9_]{1,23}');
  if (typeof manifest !== 'string') throw new Error('"manifest" must be the text of driver.json');
  if (utf8.encode(manifest).length > MANIFEST_MAX) throw new Error(`the manifest is larger than ${MANIFEST_MAX} bytes`);
  let parsed;
  try {
    parsed = JSON.parse(manifest);
  } catch (e) {
    throw new Error(`the manifest is not valid JSON: ${e.message}`);
  }
  if (parsed?.id !== id) throw new Error(`the manifest's id "${parsed?.id}" differs from the bundle id "${id}"`);
  if (!files || typeof files !== 'object' || Array.isArray(files)) throw new Error('"files" must be an object');
  const names = Object.keys(files);
  if (names.length > BUNDLE_FILES_MAX) throw new Error(`more than ${BUNDLE_FILES_MAX} files`);
  let text = 0;
  for (const name of names) {
    if (!BUNDLE_FILE.test(name)) throw new Error(`"${name}" may not be in a bundle (only src/*.c, src/*.h, LICENSE*, README*)`);
    if (typeof files[name] !== 'string') throw new Error(`"${name}" must be text`);
    text += utf8.encode(files[name]).length;
  }
  if (text > BUNDLE_TEXT_MAX) throw new Error(`the files hold ${text} bytes of text, more than ${BUNDLE_TEXT_MAX}`);
  if (wasm.length > WASM_MAX) throw new Error(`the module is ${wasm.length} bytes, more than ${WASM_MAX}`);
  const actual = await sha256Hex(wasm);
  if (sha256 !== undefined && sha256 !== actual) throw new Error('"sha256" does not match the module');
  if (!HEX64.test(parsed.code?.wasm_sha256 ?? '')) throw new Error('the manifest has no code.wasm_sha256');
  if (parsed.code.wasm_sha256 !== actual) throw new Error("the manifest's code.wasm_sha256 does not match the module");
  return { parsed, sha256: actual };
}

/**
 * Writes a bundle. `files` holds the package's other files by path (driver.json and the module are taken from
 * `manifest` and `wasm`); keys are written sorted.
 * @param {{manifest: string, files: Record<string, string>, wasm: Uint8Array}} pkg
 * @returns {Promise<string>}
 */
export async function packBundle({ manifest, files, wasm }) {
  if (!(wasm instanceof Uint8Array)) throw new Error('"wasm" must be a Uint8Array');
  let id;
  try {
    id = JSON.parse(manifest)?.id;
  } catch {
    id = undefined; // checkParts reports it
  }
  const { sha256 } = await checkParts(id, manifest, files ?? {}, wasm, undefined);
  const sorted = {};
  for (const name of Object.keys(files ?? {}).sort()) sorted[name] = files[name];
  const bundle = { czpkg: 1, id, manifest, files: sorted, wasm: toBase64(wasm), sha256 };
  return `${JSON.stringify(bundle, null, 2)}\n`;
}

/**
 * Reads and checks a bundle.
 * @param {string} text
 * @returns {Promise<{id: string, manifest: string, files: Record<string, string>, wasm: Uint8Array, sha256: string}>}
 */
export async function unpackBundle(text) {
  let b;
  try {
    b = JSON.parse(text);
  } catch (e) {
    throw new Error(`not a package bundle: ${e.message}`);
  }
  if (!b || typeof b !== 'object' || b.czpkg !== 1) throw new Error('not a package bundle ("czpkg": 1 is missing)');
  const extra = Object.keys(b).filter((k) => !['czpkg', 'id', 'manifest', 'files', 'wasm', 'sha256'].includes(k));
  if (extra.length) throw new Error(`unknown bundle key "${extra[0]}"`);
  if (typeof b.sha256 !== 'string' || !HEX64.test(b.sha256)) throw new Error('"sha256" must be 64 lower-case hex digits');
  const wasm = fromBase64(b.wasm);
  await checkParts(b.id, b.manifest, b.files, wasm, b.sha256);
  return { id: b.id, manifest: b.manifest, files: { ...b.files }, wasm, sha256: b.sha256 };
}
