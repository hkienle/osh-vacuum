/**
 * Chunked transfer of large documents (configurations, drivers, the catalog) — PLAN §6.3 "Transfer".
 *
 * Documents never travel inline: they are staged on the device with `xfer.put` + `xfer.data` and then referenced by
 * the handle `x`, or read back chunk by chunk with `xfer.read`. Every transfer is protected by a CRC-32.
 */
import { z } from 'zod';
import type { DeviceClient } from './client';
import { crc32Hex, fromBase64, toBase64, utf8 } from '../protocol/codec';
import { AppError } from '../protocol/errors';
import type { XferHandle } from '../protocol/messages';

const PutResult = z.looseObject({ x: z.union([z.number(), z.string()]), chunk: z.number().int().positive() });
const DataResult = z.looseObject({ o: z.number().int() });
const ReadResult = z.looseObject({ d: z.string(), o: z.number().int(), done: z.boolean() });

/** Attempts per chunk before the transfer fails. */
const CHUNK_RETRIES = 2;

/** Uploads a text document and returns the transfer handle to pass to the consuming command. */
export async function uploadText(client: DeviceClient, text: string): Promise<string | number> {
  const bytes = utf8.encode(text);
  const put = await client.request('xfer.put', { size: bytes.length, crc: crc32Hex(bytes) }, { schema: PutResult });
  let offset = 0;
  while (offset < bytes.length) {
    const chunk = bytes.subarray(offset, offset + put.chunk);
    const next = await withRetry(() =>
      client.request('xfer.data', { x: put.x, o: offset, d: toBase64(chunk) }, { schema: DataResult }),
    );
    offset = next.o;
  }
  return put.x;
}

/** Downloads a staged document (handle from `catalog.get`, `cfg.read`, `graph.get`, `drv.read`) as text. */
export async function downloadText(client: DeviceClient, handle: XferHandle): Promise<string> {
  const parts: Uint8Array[] = [];
  let offset = 0;
  let done = handle.size === 0;
  while (!done) {
    const res = await withRetry(() => client.request('xfer.read', { x: handle.x, o: offset }, { schema: ReadResult }));
    const chunk = fromBase64(res.d);
    parts.push(chunk);
    offset = res.o;
    done = res.done;
  }
  const bytes = concat(parts);
  if (bytes.length !== handle.size || crc32Hex(bytes) !== handle.crc.toLowerCase()) {
    throw new AppError('crc', 'The downloaded document is damaged');
  }
  return utf8.decode(bytes);
}

async function withRetry<T>(fn: () => Promise<T>): Promise<T> {
  let lastError: unknown;
  for (let attempt = 0; attempt <= CHUNK_RETRIES; attempt++) {
    try {
      return await fn();
    } catch (error) {
      lastError = error;
      if (!(error instanceof AppError) || error.code !== 'timeout') throw error;
    }
  }
  throw lastError;
}

function concat(parts: Uint8Array[]): Uint8Array {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const part of parts) {
    out.set(part, at);
    at += part.length;
  }
  return out;
}
