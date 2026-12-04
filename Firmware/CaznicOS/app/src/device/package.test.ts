import { describe, expect, it } from 'vitest';
import { formatBytes, isBundleText, packageHeader, parseBundle, readBundle, sha256Hex, shortSha, writeBundle, WASM_MAX } from './package';
import { driverHeader } from './drivers';
import { toBase64, utf8 } from '../protocol/codec';

/** The smallest module there is: the magic and version 1. The app does not look inside a module. */
const WASM = new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);

async function manifestFor(wasm: Uint8Array, extra: Record<string, unknown> = {}): Promise<string> {
  const manifest = {
    $schema: '../../schema/package-1.schema.json',
    driver: 1,
    id: 'demo_counter',
    version: '1.0.0',
    name: 'Demo counter',
    bus: 'none',
    category: 'logic',
    period_ms: 20,
    code: { abi: 1, wasm_sha256: await sha256Hex(wasm) },
    tests: [{ name: 'counts', steps: [{ after_ms: 20 }] }],
    ...extra,
  };
  return JSON.stringify(manifest, null, 2) + '\n';
}

const FILES = { 'src/demo_counter.c': '#include "caznic_driver.h"\n', 'src/cz_ports.h': '#pragma once\n', LICENSE: 'MIT\n' };

describe('SHA-256 (WebCrypto)', () => {
  it('gives the FIPS 180-2 known values', async () => {
    expect(await sha256Hex(utf8.encode('abc'))).toBe('ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad');
    expect(await sha256Hex(new Uint8Array())).toBe('e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855');
    expect(await sha256Hex(utf8.encode('abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq'))).toBe(
      '248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1',
    );
  });

  it('hashes only the bytes of a view, not its whole buffer', async () => {
    const buffer = utf8.encode('xxabcxx');
    expect(await sha256Hex(buffer.subarray(2, 5))).toBe(await sha256Hex(utf8.encode('abc')));
  });
});

describe('package bundles (.czpkg)', () => {
  it('round-trips: manifest verbatim, files sorted, module and hash', async () => {
    const manifest = await manifestFor(WASM);
    const text = await writeBundle({ manifest, files: FILES, wasm: WASM });
    const raw = JSON.parse(text) as Record<string, unknown>;
    expect(Object.keys(raw)).toEqual(['czpkg', 'id', 'manifest', 'files', 'wasm', 'sha256']);
    expect(raw).toMatchObject({ czpkg: 1, id: 'demo_counter', manifest, sha256: await sha256Hex(WASM) });
    expect(Object.keys(raw.files as object)).toEqual(['LICENSE', 'src/cz_ports.h', 'src/demo_counter.c']);
    expect(isBundleText(text)).toBe(true);
    expect(isBundleText(manifest)).toBe(false);

    const back = await readBundle(text);
    expect(back.manifest).toBe(manifest);
    expect(back.files).toEqual(FILES);
    expect(Array.from(back.wasm)).toEqual(Array.from(WASM));
  });

  it('refuses a module whose hash is not the one the package names', async () => {
    const text = await writeBundle({ manifest: await manifestFor(WASM), files: {}, wasm: WASM });
    const damaged = JSON.parse(text) as Record<string, unknown>;
    damaged.wasm = btoa('\0asm\x01\0\0\x01');
    await expect(readBundle(JSON.stringify(damaged))).rejects.toMatchObject({ code: 'invalid_driver', message: expect.stringMatching(/damaged/) });
  });

  it('checks every rule of the format', async () => {
    const manifest = await manifestFor(WASM);
    const good = JSON.parse(await writeBundle({ manifest, files: FILES, wasm: WASM })) as Record<string, unknown>;
    const broken = (change: Record<string, unknown>) => () => parseBundle(JSON.stringify({ ...good, ...change }));

    expect(broken({ czpkg: 2 })).toThrow(/czpkg/);
    expect(broken({ id: 'other_id' })).toThrow(/is not the package's id/);
    expect(broken({ id: 'Bad' })).toThrow(/no package id/);
    expect(broken({ files: { 'src/../evil.c': '' } })).toThrow(/may not be in a package/);
    expect(broken({ files: { 'demo.c': '' } })).toThrow(/may not be in a package/);
    expect(broken({ files: { 'src/a.c': 1 } })).toThrow(/paths to text/);
    expect(broken({ files: Object.fromEntries(Array.from({ length: 65 }, (_, i) => [`src/f${i}.c`, ''])) })).toThrow(/More than 64 files/);
    expect(broken({ files: { 'src/big.c': 'x'.repeat(512 * 1024 + 1) } })).toThrow(/512 kB/);
    expect(broken({ sha256: 'ABC' })).toThrow(/64 lower-case hex/);
    expect(broken({ wasm: '' })).toThrow(/1 to 196608 bytes/);
    expect(broken({ wasm: toBase64(new Uint8Array(WASM_MAX + 1)) })).toThrow(/1 to 196608 bytes/);
    expect(broken({ manifest: manifest.replace(/"wasm_sha256": "[0-9a-f]+"/, `"wasm_sha256": "${'0'.repeat(64)}"`) })).toThrow(/code\.wasm_sha256/);
    expect(broken({ manifest: '[]' })).toThrow(/JSON object/);
    expect(() => parseBundle('{"czpkg":1}')).toThrow(/needs "id"/);
    expect(() => parseBundle('not json')).toThrow(/Not valid JSON/);
  });

  it('accepts the allowed file names', async () => {
    const files = { 'src/a-b_c.1.h': '', 'LICENSE.txt': '', 'README.md': '', LICENSE: '', 'src/x.c': '' };
    const text = await writeBundle({ manifest: await manifestFor(WASM), files, wasm: WASM });
    expect(Object.keys((await readBundle(text)).files)).toEqual(['LICENSE', 'LICENSE.txt', 'README.md', 'src/a-b_c.1.h', 'src/x.c']);
  });

  it('writes nothing for a manifest that names another build', async () => {
    const manifest = await manifestFor(new Uint8Array([1, 2, 3]));
    await expect(writeBundle({ manifest, files: {}, wasm: WASM })).rejects.toMatchObject({ code: 'invalid_driver' });
  });
});

describe('package header', () => {
  it('names id, bus, addresses, what it moves, size and hash', async () => {
    const manifest = await manifestFor(WASM, {
      id: 'demo_servo',
      name: 'Demo servo',
      bus: 'i2c',
      category: 'actuator',
      i2c: { addr: ['0x40', '0x41', '0x7f'] },
      actuator: { moves: 'the demo servo', safe: ['FD 10'] },
    });
    const text = await writeBundle({ manifest, files: {}, wasm: WASM });
    const header = packageHeader(await readBundle(text));
    expect(header).toEqual({
      id: 'demo_servo',
      version: '1.0.0',
      name: 'Demo servo',
      bus: 'i2c',
      addr: ['0x40', '0x41', '0x7F'],
      moves: 'the demo servo',
      bytes: 8,
      sha256: await sha256Hex(WASM),
    });
    expect(driverHeader(text)).toMatchObject({ id: 'demo_servo', code: true, commands: true, bus: 'i2c', package: { bytes: 8 } });
  });

  it('formats sizes and short hashes for the inspector', () => {
    expect(formatBytes(900)).toBe('900 B');
    expect(formatBytes(12_595)).toBe('12.3 kB');
    expect(shortSha('ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad')).toBe('ba7816bf');
  });
});
