/** True when Web Bluetooth needs the user to pick the device again (no auto-retry). */
export function isBleManualReconnectError(message: string): boolean {
  return /gatt server is disconnected|cannot retrieve services|connect first|user cancelled|not found|no longer in range/i.test(
    message,
  );
}

export function isGattDisconnectedError(error: unknown): boolean {
  const message = error instanceof Error ? error.message : String(error);
  return isBleManualReconnectError(message);
}

/** Transient failures during the post-connect setup sequence — safe to retry in-process. */
export function isRetryableGattSetupError(error: unknown): boolean {
  const message = error instanceof Error ? error.message : String(error);
  return (
    isGattDisconnectedError(error) ||
    /gatt disconnected during connection setup|cannot read properties of null|timed out/i.test(message)
  );
}
