// build.test.mjs – buildPackage: the examples rebuild to their checked-in bytes, a tiny package builds and runs, and
// what goes wrong comes back as diagnostics with the paths the author knows. Also checks that sdk-files.mjs is fresh.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { generate, target } from '../scripts/gen-files.mjs';
import { buildPackage, CFLAGS, LDFLAGS, parseDiagnostics } from '../src/index.mjs';
import { readPackageDir } from '../src/package-dir.mjs';
import { runVectors } from './ref-host.mjs';

const examples = join(import.meta.dirname, '../examples');

const TINY = `{
  "driver": 1, "id": "tiny_add", "version": "0.1.0", "name": "Tiny add", "summary": "Adds two numbers",
  "category": "logic", "bus": "none", "period_ms": 10,
  "inputs": [ { "id": "a", "name": "A", "type": "num", "default": 0 }, { "id": "b", "name": "B", "type": "num", "default": 0 } ],
  "outputs": [ { "id": "sum", "name": "Sum", "type": "num" } ],
  "code": { "abi": 1, "wasm_sha256": "" },
  "tests": [ { "name": "adds", "steps": [ { "inputs": { "a": 2, "b": 0.5 }, "after_ms": 10, "expect": { "sum": 2.5 } } ] } ]
}
`;

const TINY_C = `#include <caznic_driver.h>
#include "cz_ports.h"

int drv_init( void ) {

  return CZ_OK;
}

int drv_poll( void ) {

  cz_out( CZ_OUT_SUM, cz_in( CZ_IN_A ) + cz_in( CZ_IN_B ) );
  return CZ_OK;
}
`;

test('sdk-files.mjs matches sdk/include and sdk/runtime (npm run gen -w @caznic/sdk)', () => {
  assert.equal(readFileSync(target, 'utf8'), generate());
});

test('the flags are the contract’s', () => {
  assert.deepEqual(
    [...CFLAGS],
    '--target=wasm32-unknown-unknown -mcpu=mvp -msign-ext -mmutable-globals -mnontrapping-fptoint -O2 -g0 -ffreestanding -nostdlib -fvisibility=hidden -Werror=date-time -ffile-prefix-map=/pkg=.'.split(' ')
  );
  const exports = ['cz_abi', 'drv_detect', 'drv_init', 'drv_poll', 'drv_safe', 'drv_stop', 'drv_write'].map((n) => `--export-if-defined=${n}`);
  assert.deepEqual([...LDFLAGS], ['--no-entry', '--stack-first', '-z', 'stack-size=16384', '--initial-memory=131072', '--max-memory=131072', '--strip-all', ...exports]);
});

for (const id of ['demo_counter', 'demo_servo', 'pid']) {
  test(`${id} rebuilds to its checked-in bytes`, { timeout: 120000 }, async () => {
    const dir = join(examples, id);
    const files = readPackageDir(dir);
    const build = await buildPackage(files);
    assert.deepEqual(build.diagnostics, []);
    assert.ok(build.ok);
    assert.deepEqual(build.wasm, new Uint8Array(readFileSync(join(dir, `${id}.wasm`))));
    assert.equal(build.sha256, JSON.parse(files['driver.json']).code.wasm_sha256);
    assert.equal(build.manifest, files['driver.json']);
    assert.equal(build.portsHeader, files['src/cz_ports.h']);
    assert.match(build.log, new RegExp(`${id}\\.wasm: ${build.wasm.length} bytes, sha256 ${build.sha256}`));
  });
}

test('a tiny package builds, gets its hash and passes its vector', { timeout: 120000 }, async () => {
  const build = await buildPackage({ 'driver.json': TINY, 'src/tiny_add.c': TINY_C });
  assert.deepEqual(build.diagnostics, []);
  assert.ok(build.ok);
  assert.match(build.sha256, /^[0-9a-f]{64}$/);
  // Only the hash changes: the author's layout stays.
  assert.equal(build.manifest, TINY.replace('"wasm_sha256": ""', `"wasm_sha256": "${build.sha256}"`));
  assert.match(build.portsHeader, /#define CZ_IN_B 1\n/);
  assert.deepEqual(await runVectors(JSON.parse(build.manifest), build.wasm), [{ name: 'adds', pass: true, msg: '' }]);
  // Same inputs, same bytes.
  const again = await buildPackage({ 'driver.json': build.manifest, 'src/tiny_add.c': TINY_C });
  assert.deepEqual(again.wasm, build.wasm);
  assert.equal(again.manifest, build.manifest);
});

test('a compile error comes back with file, line and column', { timeout: 120000 }, async () => {
  const bad = TINY_C.replace('return CZ_OK;\n}\n\nint drv_poll', 'return CZ_OK\n}\n\nint drv_poll');
  const build = await buildPackage({ 'driver.json': TINY, 'src/tiny_add.c': bad });
  assert.equal(build.ok, false);
  assert.equal(build.manifest, TINY, 'driver.json is returned unchanged');
  assert.equal(build.wasm, undefined);
  const err = build.diagnostics.find((d) => d.severity === 'error');
  assert.deepEqual({ ...err, msg: undefined }, { file: 'src/tiny_add.c', line: 6, col: 15, severity: 'error', msg: undefined });
  assert.match(err.msg, /expected ';'/);
  assert.match(build.log, /^src\/tiny_add\.c:6:15: error:/m);
  assert.doesNotMatch(build.log, /\/pkg\//, 'paths are the author’s, not the virtual file system’s');
});

test('a missing function fails at link time', { timeout: 120000 }, async () => {
  const c = TINY_C.replace('return CZ_OK;\n}\n\nint drv_poll', 'extern int helper( void );\n  return helper();\n}\n\nint drv_poll');
  const build = await buildPackage({ 'driver.json': TINY, 'src/tiny_add.c': c });
  assert.equal(build.ok, false);
  assert.ok(build.diagnostics.some((d) => d.severity === 'error' && /undefined symbol: helper/.test(d.msg)), JSON.stringify(build.diagnostics));
});

test('a module that breaks a rule is refused', { timeout: 120000 }, async () => {
  const c = TINY_C.replace('int drv_poll', 'int cz_abi( void ) {\n\n  return 1;\n}\n\nint drv_poll');
  const twice = await buildPackage({ 'driver.json': TINY, 'src/tiny_add.c': c });
  assert.equal(twice.ok, false, 'cz_abi is the runtime’s');
  const noPoll = await buildPackage({ 'driver.json': TINY, 'src/tiny_add.c': TINY_C.replace('drv_poll', 'drv_pol') });
  assert.equal(noPoll.ok, false);
  assert.deepEqual(noPoll.diagnostics, [{ file: 'tiny_add.wasm', severity: 'error', msg: 'R5: missing export drv_poll' }]);
});

test('driver.json problems are found before compiling', async () => {
  const msgs = async (manifest, files = { 'src/tiny_add.c': TINY_C }) =>
    (await buildPackage({ 'driver.json': manifest, ...files })).diagnostics.map((d) => `${d.file}: ${d.msg}`);
  assert.deepEqual(await msgs(TINY.replace(/ {2}"code".*\n/, '')), ['driver.json: there is no "code" block: add the line "code": { "abi": 1, "wasm_sha256": "" }']);
  assert.deepEqual(await msgs(TINY.replace('"abi": 1', '"abi": 2')), ['driver.json: "code.abi" must be 1']);
  assert.deepEqual(await msgs(TINY.replace(', "wasm_sha256": ""', '')), ['driver.json: the "code" block has no "wasm_sha256": add "wasm_sha256": "" to it']);
  assert.deepEqual(await msgs(TINY, {}), ['src: there are no sources: add src/tiny_add.c']);
  assert.deepEqual(await msgs(TINY, { 'src/x/y.c': '' }), [
    'src/x/y.c: only src/<name>.c and src/<name>.h are built (no folders below src)',
    'src: there are no sources: add src/tiny_add.c',
  ]);
  assert.match((await msgs('{ nope'))[0], /^driver\.json: not valid JSON/);
  assert.deepEqual(await msgs(undefined), ['driver.json: driver.json is missing']);
  assert.match((await msgs(TINY.replace('"tiny_add"', '"Tiny"')))[0], /^driver\.json: .*"id"/);
});

test('parseDiagnostics reads clang and wasm-ld lines', () => {
  const log = [
    'src/a.c:3:7: warning: unused variable \'x\' [-Wunused-variable]',
    '    3 |   int x;',
    '      |       ^',
    'src/a.c:9:1: fatal error: \'nope.h\' file not found',
    'wasm-ld: error: src/a.o: undefined symbol: helper',
    'clang: note: diagnostic msg: something',
    'not a diagnostic',
  ].join('\n');
  assert.deepEqual(parseDiagnostics(log), [
    { file: 'src/a.c', line: 3, col: 7, severity: 'warning', msg: "unused variable 'x' [-Wunused-variable]" },
    { file: 'src/a.c', line: 9, col: 1, severity: 'error', msg: "'nope.h' file not found" },
    { file: 'wasm-ld', severity: 'error', msg: 'src/a.o: undefined symbol: helper' },
    { file: 'clang', severity: 'note', msg: 'diagnostic msg: something' },
  ]);
});
