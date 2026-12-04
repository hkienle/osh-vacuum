import { describe, expect, it } from 'vitest';
import { LineDecoder, MAX_LINE_BYTES, encodeLine } from './framing';
import { crc32Hex, fromBase64, toBase64, utf8 } from './codec';

describe('framing', () => {
  it('splits lines across chunk boundaries', () => {
    const seen: unknown[] = [];
    const decoder = new LineDecoder((m) => seen.push(m));
    const bytes = encodeLine({ req: 1, ok: true });
    decoder.push(bytes.subarray(0, 5));
    decoder.push(bytes.subarray(5));
    expect(seen).toEqual([{ req: 1, ok: true }]);
  });

  it('ignores boot noise and counts bad JSON', () => {
    const seen: unknown[] = [];
    const decoder = new LineDecoder((m) => seen.push(m));
    decoder.push(utf8.encode('ESP-ROM:esp32s3\n{broken\n{"t":"sys"}\n'));
    expect(seen).toEqual([{ t: 'sys' }]);
    expect(decoder.stats.ignored).toBe(1);
    expect(decoder.stats.badJson).toBe(1);
  });

  it('drops over-long lines and recovers', () => {
    const seen: unknown[] = [];
    const decoder = new LineDecoder((m) => seen.push(m));
    decoder.push(utf8.encode('{"x":"' + 'a'.repeat(MAX_LINE_BYTES) + '"}\n{"ok":1}\n'));
    expect(seen).toEqual([{ ok: 1 }]);
    expect(decoder.stats.overflows).toBe(1);
  });
});

describe('codec', () => {
  it('computes the standard CRC-32', () => {
    expect(crc32Hex(utf8.encode('123456789'))).toBe('cbf43926');
  });

  it('round-trips base64', () => {
    const bytes = new Uint8Array([0, 1, 2, 250, 251, 255]);
    expect(fromBase64(toBase64(bytes))).toEqual(bytes);
  });
});
