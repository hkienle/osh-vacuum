/**
 * Line framing of the link protocol (PLAN §6.1).
 *
 * A message is one line of UTF-8 JSON terminated by "\n", at most 2048 bytes. Lines that do not start with "{" are
 * ignored (the ESP32 ROM prints plain text after a reset), and an over-long line is dropped as a whole so the stream
 * resynchronises at the next newline.
 */

export const MAX_LINE_BYTES = 2048;

const NEWLINE = 0x0a;
const OPEN_BRACE = 0x7b;
const encoder = new TextEncoder();
const decoder = new TextDecoder('utf-8', { fatal: false });

/** Encodes one message as a newline-terminated line. Throws when the result exceeds the line limit. */
export function encodeLine(message: unknown): Uint8Array {
  const bytes = encoder.encode(JSON.stringify(message) + '\n');
  if (bytes.length > MAX_LINE_BYTES) {
    throw new Error(`message too long for one line (${bytes.length} > ${MAX_LINE_BYTES} bytes)`);
  }
  return bytes;
}

/** Statistics of a decoder, shown in Expert mode. */
export interface LineStats {
  lines: number;
  ignored: number;
  overflows: number;
  badJson: number;
}

/**
 * Reassembles lines from arbitrary byte chunks and parses them as JSON objects.
 * Feed bytes with `push`; complete messages are delivered to the callback in order.
 */
export class LineDecoder {
  private buffer = new Uint8Array(MAX_LINE_BYTES);
  private length = 0;
  private overflowing = false;
  readonly stats: LineStats = { lines: 0, ignored: 0, overflows: 0, badJson: 0 };

  constructor(private readonly onMessage: (message: Record<string, unknown>) => void) {}

  push(chunk: Uint8Array): void {
    for (const byte of chunk) {
      if (byte === NEWLINE) this.endLine();
      else this.append(byte);
    }
  }

  reset(): void {
    this.length = 0;
    this.overflowing = false;
  }

  private append(byte: number): void {
    if (this.overflowing) return;
    if (this.length >= MAX_LINE_BYTES) {
      this.overflowing = true;
      this.stats.overflows++;
      return;
    }
    this.buffer[this.length++] = byte;
  }

  private endLine(): void {
    const complete = !this.overflowing && this.length > 0;
    const line = complete ? this.buffer.subarray(0, this.length) : null;
    this.reset();
    if (line) this.deliver(line);
  }

  private deliver(line: Uint8Array): void {
    if (line[0] !== OPEN_BRACE) {
      this.stats.ignored++;
      return;
    }
    try {
      const parsed: unknown = JSON.parse(decoder.decode(line));
      if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
        this.stats.lines++;
        this.onMessage(parsed as Record<string, unknown>);
      } else {
        this.stats.badJson++;
      }
    } catch {
      this.stats.badJson++;
    }
  }
}
