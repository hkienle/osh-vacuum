// Tests for esp-image.mjs (node --test). copy-firmware.mjs also checks the generator against every real build.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { MiB, imageFlashMb, imageIntact, layoutProblems, parsePartitionCsv, partitionTable, withFlashSize } from './esp-image.mjs';

const firmware = join(dirname(fileURLToPath(import.meta.url)), '../firmware');
const csv = (name) => parsePartitionCsv(readFileSync(join(firmware, name), 'utf8'));

const LAYOUTS = [
  ['partitions.csv', 16],
  ['partitions-8mb.csv', 8],
  ['partitions-4mb.csv', 4],
];

test('every layout fits its chip and no smaller one', () => {
  for (const [file, mb] of LAYOUTS) {
    assert.deepEqual(layoutProblems(csv(file), mb * MiB), [], file);
    assert.notDeepEqual(layoutProblems(csv(file), (mb / 2) * MiB), [], file);
  }
});

test('every layout starts like the 16 MB one, so the shared images land in the same place', () => {
  const head = (rows) => rows.filter((r) => ['nvs', 'otadata', 'phy_init'].includes(r.name) || r.name === 'ota_0').map((r) => [r.name, r.offset]);
  for (const [file] of LAYOUTS) assert.deepEqual(head(csv(file)), head(csv('partitions.csv')), file);
});

test('the two app slots are equal in every layout', () => {
  for (const [file] of LAYOUTS) {
    const apps = csv(file).filter((r) => r.type === 'app');
    assert.equal(apps.length, 2, file);
    assert.equal(apps[0].size, apps[1].size, file);
  }
});

test('the binary table has gen_esp32part.py’s entry layout and MD5', () => {
  const table = partitionTable(parsePartitionCsv('nvs, data, nvs, 0x9000, 0x6000\nota_0, app, ota_0, 0x10000, 1M, readonly\n'));
  assert.equal(table.length, 0xc00);
  assert.deepEqual([...table.subarray(0, 4)], [0xaa, 0x50, 0x01, 0x02]);
  assert.equal(table.readUInt32LE(4), 0x9000);
  assert.equal(table.readUInt32LE(8), 0x6000);
  assert.equal(table.subarray(12, 28).toString('utf8').replace(/\0+$/, ''), 'nvs');
  assert.deepEqual([...table.subarray(32, 36)], [0xaa, 0x50, 0x00, 0x10]);
  assert.equal(table.readUInt32LE(40), MiB);
  assert.equal(table.readUInt32LE(60), 2); // readonly
  assert.deepEqual([...table.subarray(64, 66)], [0xeb, 0xeb]);
  assert.deepEqual(table.subarray(80, 96), createHash('md5').update(table.subarray(0, 64)).digest());
  assert.ok(table.subarray(96).every((b) => b === 0xff));
});

test('the CSV parser rejects what the generator cannot place', () => {
  assert.throws(() => parsePartitionCsv('x, data, nvs, , 0x1000'), /offset is missing/);
  assert.throws(() => parsePartitionCsv('x, data, fatfs, 0x9000, 0x1000'), /unknown data subtype/);
  assert.throws(() => parsePartitionCsv('x, code, ota_0, 0x10000, 0x1000'), /unknown type/);
  assert.match(layoutProblems(parsePartitionCsv('a, app, ota_0, 0x18000, 0x10000'), 16 * MiB).join(), /not a multiple/);
  assert.match(layoutProblems(parsePartitionCsv('a, data, nvs, 0x9000, 0x2000\nb, data, phy, 0xa000, 0x1000'), 16 * MiB).join(), /inside/);
});

/** A minimal ESP image: header, one segment, checksum padding, appended SHA-256. */
function fakeImage(sizeCode = 0x4) {
  const image = Buffer.alloc(24 + 8 + 16 + 32, 0);
  image[0] = 0xe9;
  image[1] = 1;
  image[2] = 0x02;
  image[3] = (sizeCode << 4) | 0x0f;
  image[23] = 1;
  createHash('sha256').update(image.subarray(0, image.length - 32)).digest().copy(image, image.length - 32);
  return image;
}

test('a bootloader gets another flash size and a matching digest', () => {
  const image = fakeImage();
  assert.equal(imageFlashMb(image), 16);
  for (const mb of [4, 8, 32]) {
    const patched = withFlashSize(image, mb);
    assert.equal(imageFlashMb(patched), mb);
    assert.equal(patched[3] & 0x0f, 0x0f, 'the flash frequency stays');
    assert.ok(imageIntact(patched));
    assert.deepEqual(patched.subarray(4, -32), image.subarray(4, -32));
  }
  assert.deepEqual(withFlashSize(image, 16), image);
  assert.equal(imageFlashMb(image), 16, 'the original is untouched');
});

test('a damaged or foreign image is never patched', () => {
  const damaged = fakeImage();
  damaged[30] ^= 1;
  assert.throws(() => withFlashSize(damaged, 8), /damaged/);
  const foreign = fakeImage();
  foreign[0] = 0;
  assert.throws(() => withFlashSize(foreign, 8), /not an ESP image/);
  assert.throws(() => withFlashSize(fakeImage(), 3), /no flash size code/);
});
