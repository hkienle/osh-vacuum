/**
 * Chunked transfer of large documents (configurations, drivers, the catalog) and of code modules — PLAN §6.3
 * "Transfer", M23 contract §2.8.
 *
 * Documents never travel inline: they are staged on the device with `xfer.put` + `xfer.data` and then referenced by
 * the handle `x`, or read back chunk by chunk with `xfer.read`. Every transfer is protected by a CRC-32. Slots are
 * binary-safe; a module upload names its SHA-256, and when the device already holds those bytes (`have`) nothing is
 * sent at all.
 */
import { z } from 'zod';
import type { DeviceClient } from './client';
import { crc32Hex, fromBase64, toBase64, utf8 } from '../protocol/codec';
import { AppError } from '../protocol/errors';
import { PutResult, type XferHandle } from '../protocol/messages';

const DataResult = z.looseObject({ o: z.number().int() });
const ReadResult = z.looseObject({ d: z.string(), o: z.number().int(), done: z.boolean() });

/** Attempts per chunk before the transfer fails. */
const CHUNK_RETRIES = 2;

/** Uploads a text document and returns the transfer handle to pass to the consuming command. */
export async function uploadText(client: DeviceClient, text: string): Promise<string | number> {
  return (await uploadBytes(client, utf8.encode(text))).x;
}

/**
 * Uploads bytes and returns the handle. With `sha256` the device may answer `have` (it holds these bytes already: the
 * module it last checked, tested or installed, or an installed one); then nothing is sent and `skipped` is true.
 */
export async function uploadBytes(client: DeviceClient, bytes: Uint8Array, opts: { sha256?: string } = {}): Promise<{ x: string | number; skipped: boolean }> {
  const args = { size: bytes.length, crc: crc32Hex(bytes), ...(opts.sha256 ? { sha256: opts.sha256 } : {}) };
  const put = await client.request('xfer.put', args, { schema: PutResult });
  if (put.have) return { x: put.x, skipped: true };
  try {
    let offset = 0;
    while (offset < bytes.length) {
      const end = Math.min(offset + put.chunk, bytes.length);
      offset = await sendChunk(client, put.x, offset, bytes.subarray(offset, end));
      if (offset !== end) throw new AppError('protocol', `The device expected offset ${offset} instead of ${end}`);
    }
  } catch (error) {
    // An unfinished upload is never evicted: free its slot now rather than after 30 s, so a retry is not "busy".
    dropSlot(client, put.x);
    throw error;
  }
  return { x: put.x, skipped: false };
}

/** Frees a staged slot without waiting (an upload that will not be consumed). */
export function dropSlot(client: DeviceClient, x: string | number): void {
  client.request('xfer.drop', { x }).catch(() => undefined);
}

/** Downloads a staged document (handle from `catalog.get`, `cfg.read`, `graph.get`, `drv.read`) as text. */
export async function downloadText(client: DeviceClient, handle: XferHandle): Promise<string> {
  return utf8.decode(await downloadBytes(client, handle));
}

/** Downloads staged bytes (a module from `drv.read` with `part: "wasm"`), checked against size and CRC. */
export async function downloadBytes(client: DeviceClient, handle: XferHandle): Promise<Uint8Array> {
  const parts: Uint8Array[] = [];
  let offset = 0;
  let done = handle.size === 0;
  while (!done) {
    const res = await withRetry(() => client.request('xfer.read', { x: handle.x, o: offset }, { schema: ReadResult }));
    const chunk = fromBase64(res.d);
    // Every answer must move forward and stay inside the announced size, or a confused device could loop forever.
    const next = offset + chunk.length;
    if (res.o !== next || next > handle.size || (chunk.length === 0 && !res.done)) {
      throw new AppError('protocol', `The device sent a chunk that does not fit at offset ${offset}`);
    }
    parts.push(chunk);
    offset = next;
    done = res.done;
  }
  const bytes = concat(parts);
  if (bytes.length !== handle.size || crc32Hex(bytes) !== handle.crc.toLowerCase()) {
    throw new AppError('crc', 'The downloaded document is damaged');
  }
  return bytes;
}

/**
 * Sends one chunk and returns the device's next offset. A chunk is retried after a timeout; if the retry is refused as
 * out of order, the timed-out attempt did arrive and counts as sent. The CRC checked by the device catches anything else.
 */
async function sendChunk(client: DeviceClient, x: string | number, offset: number, chunk: Uint8Array): Promise<number> {
  const args = { x, o: offset, d: toBase64(chunk) };
  let retried = false;
  return withRetry(async () => {
    try {
      return (await client.request('xfer.data', args, { schema: DataResult })).o;
    } catch (error) {
      if (retried && error instanceof AppError && error.code === 'bad_args') return offset + chunk.length;
      throw error;
    } finally {
      retried = true;
    }
  });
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
