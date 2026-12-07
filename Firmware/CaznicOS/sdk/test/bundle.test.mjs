// bundle.test.mjs – <id>.czpkg: a roundtrip of each example and every rule of the format (M23 contract §2.6).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { packBundle, sha256Hex, unpackBundle } from '../src/index.mjs';
import { bundleFiles, readPackageDir } from '../src/package-dir.mjs';

const examples = join(import.meta.dirname, '../examples');

function example(id) {
  const files = readPackageDir(join(examples, id));
  return { manifest: files['driver.json'], files: bundleFiles(files), wasm: new Uint8Array(readFileSync(join(examples, id, `${id}.wasm`))) };
}

/** A small valid package with a module of our choosing (the rules do not look inside it). */
async function tiny(wasm = new Uint8Array([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0])) {
  const sha = await sha256Hex(wasm);
  const manifest = JSON.stringify({ id: 'tiny_pkg', code: { abi: 1, wasm_sha256: sha } });
  return { manifest, files: { 'src/tiny.c': 'int x;\n' }, wasm, sha };
}

for (const id of ['demo_counter', 'demo_servo', 'pid']) {
  test(`${id} survives a roundtrip`, async () => {
    const pkg = example(id);
    const text = await packBundle(pkg);
    const back = await unpackBundle(text);
    assert.equal(back.id, id);
    assert.equal(back.manifest, pkg.manifest);
    assert.deepEqual(back.files, pkg.files);
    assert.deepEqual(back.wasm, pkg.wasm);
    assert.equal(back.sha256, JSON.parse(pkg.manifest).code.wasm_sha256);
    assert.ok(back.files['src/cz_ports.h'], 'the generated header travels with the sources');
  });
}

test('the written shape is pinned: keys in order, files sorted', async () => {
  const { manifest, wasm, sha } = await tiny();
  const text = await packBundle({ manifest, files: { 'src/b.c': 'b', 'LICENSE': 'l', 'src/a.h': 'a' }, wasm });
  const b = JSON.parse(text);
  assert.deepEqual(Object.keys(b), ['czpkg', 'id', 'manifest', 'files', 'wasm', 'sha256']);
  assert.equal(b.czpkg, 1);
  assert.equal(b.id, 'tiny_pkg');
  assert.deepEqual(Object.keys(b.files), ['LICENSE', 'src/a.h', 'src/b.c']);
  assert.equal(b.wasm, Buffer.from(wasm).toString('base64'));
  assert.equal(b.sha256, sha);
});

test('writers refuse files a bundle may not carry', async () => {
  const { manifest, wasm } = await tiny();
  for (const name of ['driver.json', 'src/sub/a.c', 'src/a.cpp', 'tiny_pkg.wasm', 'notes.txt', '../x.c']) {
    await assert.rejects(packBundle({ manifest, files: { [name]: 'x' }, wasm }), /may not be in a bundle/, name);
  }
  const many = {};
  for (let k = 0; k < 65; k++) many[`src/f${k}.c`] = '';
  await assert.rejects(packBundle({ manifest, files: many, wasm }), /more than 64 files/);
  await assert.rejects(packBundle({ manifest, files: { 'src/big.c': 'x'.repeat(512 * 1024 + 1) }, wasm }), /more than 524288/);
  await assert.rejects(packBundle({ manifest, files: { 'src/a.c': 3 }, wasm }), /must be text/);
});

test('the module: size and hashes', async () => {
  const big = new Uint8Array(196609);
  const { manifest } = await tiny(big);
  await assert.rejects(packBundle({ manifest, files: {}, wasm: big }), /more than 196608/);
  const { manifest: other } = await tiny(new Uint8Array([1, 2, 3]));
  await assert.rejects(packBundle({ manifest: other, files: {}, wasm: new Uint8Array([4]) }), /code\.wasm_sha256 does not match/);
  await assert.rejects(packBundle({ manifest: '{"id":"tiny_pkg"}', files: {}, wasm: new Uint8Array(1) }), /no code\.wasm_sha256/);
});

test('readers check every rule', async () => {
  const pkg = await tiny();
  const good = JSON.parse(await packBundle(pkg));
  const variant = (change) => JSON.stringify({ ...good, ...change });
  await unpackBundle(JSON.stringify(good));
  await assert.rejects(unpackBundle('not json'), /not a package bundle/);
  await assert.rejects(unpackBundle(variant({ czpkg: 2 })), /"czpkg": 1/);
  await assert.rejects(unpackBundle(variant({ extra: 1 })), /unknown bundle key "extra"/);
  await assert.rejects(unpackBundle(variant({ id: 'other_id' })), /differs from the bundle id/);
  await assert.rejects(unpackBundle(variant({ sha256: '0'.repeat(64) })), /"sha256" does not match/);
  await assert.rejects(unpackBundle(variant({ sha256: 'ABC' })), /64 lower-case hex/);
  await assert.rejects(unpackBundle(variant({ wasm: '***' })), /not Base64/);
  await assert.rejects(unpackBundle(variant({ files: { 'bin/x': '' } })), /may not be in a bundle/);
  await assert.rejects(unpackBundle(variant({ manifest: '{' })), /not valid JSON/);
  await assert.rejects(unpackBundle(variant({ manifest: ' '.repeat(16385) })), /larger than 16384/);
});
