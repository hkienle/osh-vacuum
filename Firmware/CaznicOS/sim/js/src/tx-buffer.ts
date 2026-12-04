/** Collects the device's output during one step and hands it on as a single block. */
export class TxBuffer {
  private parts: Uint8Array[] = [];
  private length = 0;

  push(bytes: Uint8Array): void {
    this.parts.push(bytes);
    this.length += bytes.length;
  }

  /** Everything collected since the last call, or null when nothing was sent. */
  take(): Uint8Array | null {
    if (this.length === 0) return null;
    const out = new Uint8Array(this.length);
    let offset = 0;
    for (const part of this.parts) {
      out.set(part, offset);
      offset += part.length;
    }
    this.parts = [];
    this.length = 0;
    return out;
  }
}
