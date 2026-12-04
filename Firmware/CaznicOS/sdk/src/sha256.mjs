// sha256.mjs – SHA-256 as lower-case hex, through WebCrypto (Node 22 and the desktop webviews have crypto.subtle).

/**
 * @param {Uint8Array} bytes
 * @returns {Promise<string>}
 */
export async function sha256Hex(bytes) {
  // The cast only narrows the buffer type for TypeScript; module bytes never live in a SharedArrayBuffer.
  const digest = new Uint8Array(await globalThis.crypto.subtle.digest('SHA-256', /** @type {Uint8Array<ArrayBuffer>} */ (bytes)));
  let hex = '';
  for (const b of digest) hex += b.toString(16).padStart(2, '0');
  return hex;
}
