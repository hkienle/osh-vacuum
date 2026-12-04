/**
 * Device error codes (PLAN §6.4) and the app's own error type.
 *
 * Every error carries a stable `code` for programs (and MCP clients) and an English `message` for people. `hint` says
 * what to do about it, in one sentence.
 */

/** Hints the app adds to device error codes. Kept in one place so wording is reviewed together. */
const DEVICE_HINTS: Record<string, string> = {
  bad_json: 'The app sent a malformed request. Update the app.',
  unknown_cmd: 'The firmware does not know this command. Update the firmware.',
  bad_args: 'A value was out of range or missing.',
  busy: 'Another app is controlling the device. Disconnect it or take control.',
  not_found: 'It no longer exists on the device. Refresh and try again.',
  exists: 'Choose a different name.',
  in_use: 'It is used by the running or active configuration.',
  too_large: 'The document exceeds the device limit.',
  crc: 'The transfer was damaged. Try again.',
  expired: 'The transfer took too long. Try again.',
  invalid_graph: 'Fix the listed problems first.',
  invalid_driver: 'Fix the listed problems in the driver file.',
  i2c: 'Check the cable and the address of the device.',
  refused: 'A safety rule blocks this action.',
  storage: 'The device storage failed or is full.',
  unsupported: 'Not available with this firmware.',
  internal: 'The firmware hit a bug. The device log has details.',
  trap: 'The custom block\'s code crashed. Fix its code and build it again.',
  budget: 'The custom block\'s code took longer than its limit for one step. Make it do less per call.',
  stopped: 'The custom block failed three times in a row and was stopped. Fix its code, then change the configuration to retry.',
  timeout: 'The device did not answer in time. Check the connection.',
  disconnected: 'The device is not connected.',
  app_error: 'Something went wrong in the app, not on the device. Reload the app if it keeps happening.',
  protocol: 'The device answered something the app did not expect. Update the app or the firmware.',
  fw_too_old: 'Update the firmware.',
  fw_too_new: 'Update the app.',
};

/** An error with a stable code. Thrown by the device client and by App API commands. */
export class AppError extends Error {
  readonly code: string;
  readonly hint: string | undefined;
  /** A problem list (invalid_graph, invalid_driver) or an object (i2c: code and address). */
  readonly details: unknown;

  constructor(code: string, message: string, opts: { hint?: string; details?: unknown } = {}) {
    super(message);
    this.name = 'AppError';
    this.code = code;
    this.hint = opts.hint ?? DEVICE_HINTS[code];
    this.details = opts.details;
  }

  /** Plain object for logs, the activity feed and MCP results. */
  toJSON(): { code: string; message: string; hint?: string; details?: unknown } {
    return {
      code: this.code,
      message: this.message,
      ...(this.hint ? { hint: this.hint } : {}),
      ...(this.details !== undefined ? { details: this.details } : {}),
    };
  }
}

/** Normalises anything thrown into an AppError. Errors that did not come from the device are the app's own. */
export function toAppError(error: unknown): AppError {
  if (error instanceof AppError) return error;
  if (error instanceof Error) return new AppError('app_error', error.message);
  return new AppError('app_error', String(error));
}
