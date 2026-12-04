// esp-image.mjs – The ESP-IDF image formats copy-firmware.mjs builds once per flash size (PLAN §3.6):
//
// - the partition table, byte for byte as ESP-IDF's components/partition_table/gen_esp32part.py writes it
//   (copy-firmware.mjs checks this against the table of the real build every time);
// - the bootloader with another flash size in its image header. The flash driver takes the chip size from the
//   bootloader header (CONFIG_SPI_FLASH_SIZE_OVERRIDE is off), and refuses to start when the header claims more than
//   the chip has. The app image is the same for every size.
import { createHash } from 'node:crypto';

export const MiB = 1024 * 1024;

const TABLE_BYTES = 0xc00; // gen_esp32part.py MAX_PARTITION_LENGTH, padded with 0xff
const TABLE_END = 0x9000; // the table sits at 0x8000 (CONFIG_PARTITION_TABLE_OFFSET), one sector
const APP_ALIGN = 0x10000;
const DATA_ALIGN = 0x1000;
const LABEL_BYTES = 16;

const TYPES = { app: 0x00, data: 0x01 };
const SUBTYPES = {
  app: {
    factory: 0x00,
    test: 0x20,
    ...Object.fromEntries(Array.from({ length: 16 }, (_, i) => [`ota_${i}`, 0x10 + i])),
  },
  data: {
    ota: 0x00,
    phy: 0x01,
    nvs: 0x02,
    coredump: 0x03,
    nvs_keys: 0x04,
    efuse: 0x05,
    undefined: 0x06,
    esphttpd: 0x80,
    fat: 0x81,
    spiffs: 0x82,
    littlefs: 0x83,
  },
};
const FLAGS = { encrypted: 0, readonly: 1 };

/** ESP image header byte 3, high nibble: the flash size. */
const FLASH_SIZE_CODES = { 1: 0x0, 2: 0x1, 4: 0x2, 8: 0x3, 16: 0x4, 32: 0x5, 64: 0x6, 128: 0x7 };
const IMAGE_MAGIC = 0xe9;
const HASH_APPENDED_AT = 23; // esp_image_header_t.hash_appended
const DIGEST_BYTES = 32;

/** "0x1e0000", "4096", "64K", "3M". */
function parseSize(text, what) {
  const match = /^(0x[0-9a-f]+|\d+)([km]?)$/i.exec(text);
  if (!match) throw new Error(`${what}: "${text}" is not a number`);
  const value = Number(match[1]);
  return value * ({ '': 1, k: 1024, m: MiB }[match[2].toLowerCase()] ?? 1);
}

/** The rows of an ESP-IDF partition CSV. Offsets must be given: these layouts are placed by hand. */
export function parsePartitionCsv(text) {
  const rows = [];
  for (const [index, raw] of text.split(/\r?\n/).entries()) {
    const line = raw.replace(/#.*/, '').trim();
    if (!line) continue;
    const [name = '', type = '', subtype = '', offset = '', size = '', flags = ''] = line.split(',').map((f) => f.trim());
    const where = `line ${index + 1} (${name || '?'})`;
    if (!(type in TYPES)) throw new Error(`${where}: unknown type "${type}"`);
    if (!(subtype in SUBTYPES[type])) throw new Error(`${where}: unknown ${type} subtype "${subtype}"`);
    if (!offset) throw new Error(`${where}: the offset is missing`);
    const flagList = flags ? flags.split(':').map((f) => f.trim()).filter(Boolean) : [];
    for (const flag of flagList) if (!(flag in FLAGS)) throw new Error(`${where}: unknown flag "${flag}"`);
    rows.push({
      name,
      type,
      subtype,
      offset: parseSize(offset, `${where} offset`),
      size: parseSize(size, `${where} size`),
      flags: flagList,
    });
  }
  return rows;
}

/** Everything that would make a layout unusable on a chip of `flashBytes`; empty when it is fine. */
export function layoutProblems(rows, flashBytes) {
  const problems = [];
  const names = new Set();
  let end = TABLE_END;
  for (const row of [...rows].sort((a, b) => a.offset - b.offset)) {
    if (names.has(row.name)) problems.push(`${row.name}: the name is used twice`);
    names.add(row.name);
    if (!row.name || Buffer.byteLength(row.name) > LABEL_BYTES) problems.push(`${row.name}: names have 1 to 16 bytes`);
    const align = row.type === 'app' ? APP_ALIGN : DATA_ALIGN;
    if (row.offset % align) problems.push(`${row.name}: offset 0x${row.offset.toString(16)} is not a multiple of 0x${align.toString(16)}`);
    if (row.size <= 0 || row.size % DATA_ALIGN) problems.push(`${row.name}: size 0x${row.size.toString(16)} is not a whole number of 4 kB sectors`);
    if (row.offset < end) problems.push(`${row.name}: starts at 0x${row.offset.toString(16)}, inside what comes before (up to 0x${end.toString(16)})`);
    end = Math.max(end, row.offset + row.size);
  }
  if (end > flashBytes) problems.push(`the layout ends at 0x${end.toString(16)}, beyond the ${flashBytes / MiB} MB flash`);
  return problems;
}

/** The binary partition table, as gen_esp32part.py writes it (with its MD5 entry). */
export function partitionTable(rows) {
  if ((rows.length + 1) * 32 >= TABLE_BYTES) throw new Error('the partition table has too many entries');
  const table = Buffer.alloc(TABLE_BYTES, 0xff);
  let at = 0;
  for (const row of rows) {
    table.writeUInt8(0xaa, at);
    table.writeUInt8(0x50, at + 1);
    table.writeUInt8(TYPES[row.type], at + 2);
    table.writeUInt8(SUBTYPES[row.type][row.subtype], at + 3);
    table.writeUInt32LE(row.offset, at + 4);
    table.writeUInt32LE(row.size, at + 8);
    table.fill(0, at + 12, at + 12 + LABEL_BYTES);
    table.write(row.name, at + 12, LABEL_BYTES, 'utf8');
    table.writeUInt32LE(row.flags.reduce((bits, flag) => bits | (1 << FLAGS[flag]), 0), at + 28);
    at += 32;
  }
  const md5 = createHash('md5').update(table.subarray(0, at)).digest();
  table.fill(0xeb, at, at + 2); // MD5_PARTITION_BEGIN: 0xebeb, 14 × 0xff, then the digest
  md5.copy(table, at + 16);
  return table;
}

function checkImage(image) {
  if (image.length < 24 + DIGEST_BYTES || image[0] !== IMAGE_MAGIC) throw new Error('not an ESP image (magic byte 0xe9 missing)');
}

function digestProblem(image) {
  if (image[HASH_APPENDED_AT] !== 1) return null;
  const body = image.subarray(0, image.length - DIGEST_BYTES);
  const stored = image.subarray(image.length - DIGEST_BYTES);
  return createHash('sha256').update(body).digest().equals(stored) ? null : 'its appended SHA-256 does not match';
}

/** The flash size in an ESP image header, in MB. */
export function imageFlashMb(image) {
  checkImage(image);
  const code = image[3] >> 4;
  const entry = Object.entries(FLASH_SIZE_CODES).find(([, c]) => c === code);
  if (!entry) throw new Error(`unknown flash size code ${code} in the image header`);
  return Number(entry[0]);
}

/**
 * A copy of `image` (the bootloader) whose header says `flashMb` of flash, with the appended SHA-256 recomputed, as
 * esptool does for --flash-size. The image must be intact before: a wrong digest is never "repaired".
 */
export function withFlashSize(image, flashMb) {
  checkImage(image);
  const code = FLASH_SIZE_CODES[flashMb];
  if (code === undefined) throw new Error(`no flash size code for ${flashMb} MB`);
  const problem = digestProblem(image);
  if (problem) throw new Error(`the image is damaged: ${problem}`);
  const out = Buffer.from(image);
  out[3] = (code << 4) | (out[3] & 0x0f);
  if (out[HASH_APPENDED_AT] === 1) {
    createHash('sha256').update(out.subarray(0, out.length - DIGEST_BYTES)).digest().copy(out, out.length - DIGEST_BYTES);
  }
  return out;
}

/** True when an image's appended SHA-256 (if it has one) matches. */
export function imageIntact(image) {
  checkImage(image);
  return digestProblem(image) === null;
}
