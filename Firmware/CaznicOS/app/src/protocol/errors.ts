/**
 * Device error codes (PLAN §6.4) and the app's own error type.
 *
 * Every error carries a stable `code` for programs (and MCP clients) and an English `message` for people. `hint` says
 * what to do about it, in one sentence.
 */
import { z } from 'zod';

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
  // As top-level errors these come from the device's own transfers (spi.xfer, uart.xfer, drv.test): about the module.
  bus: 'The bus to the module failed. Check its wiring, its power and the settings of the transfer.',
  timeout: 'The module did not answer in time. Check its wiring, its power and its address or chip select.',
  disconnected: 'The device is not connected.',
  app_error: 'Something went wrong in the app, not on the device. Reload the app if it keeps happening.',
  protocol: 'The device answered something the app did not expect. Update the app or the firmware.',
  fw_too_old: 'Update the firmware.',
  fw_too_new: 'Update the app.',
};

/** The hint of a request the device itself never answered (the client's own timeout). */
export const LINK_TIMEOUT_HINT = 'The device did not answer in time. Check the connection.';

/** A message that already says what is wrong with a value ("must be …", "is missing") needs no general bad_args hint. */
const EXPLAINS = /\b(must|missing|needs?|give|pass|cannot|only|leave|not|no|too|range|expected|unknown|invalid|use|is a|is an)\b/i;

function defaultHint(code: string, message: string): string | undefined {
  if (code === 'bad_args' && EXPLAINS.test(message)) return undefined;
  return DEVICE_HINTS[code];
}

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
    this.hint = opts.hint ?? defaultHint(code, message);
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

// ---------------------------------------------------------------------------------------------------------------------
// Schema errors in plain words

const TYPE_WORDS: Record<string, string> = {
  number: 'a number',
  int: 'a whole number',
  string: 'text',
  boolean: 'true or false',
  object: 'an object',
  record: 'an object',
  array: 'a list',
  tuple: 'a list',
};

/**
 * The words of a schema error (App API input, documents) for people: "must be 3 or more" instead of zod's "Too small:
 * expected number to be >=3". Undefined leaves zod's own text (rare codes). Messages a schema sets itself win.
 */
export function plainSchemaIssue(issue: z.core.$ZodRawIssue): string | undefined {
  switch (issue.code) {
    case 'invalid_type':
      return issue.input === undefined ? 'is missing' : `must be ${TYPE_WORDS[issue.expected] ?? issue.expected}`;
    case 'too_small': {
      const min = Number(issue.minimum);
      if (issue.origin === 'string') return min <= 1 ? 'must not be empty' : `must have at least ${min} characters`;
      if (issue.origin === 'array' || issue.origin === 'set') return `needs at least ${min} ${min === 1 ? 'entry' : 'entries'}`;
      return issue.inclusive === false ? `must be more than ${min}` : `must be ${min} or more`;
    }
    case 'too_big': {
      const max = Number(issue.maximum);
      if (issue.origin === 'string') return `must have at most ${max} characters`;
      if (issue.origin === 'array' || issue.origin === 'set') return `takes at most ${max} ${max === 1 ? 'entry' : 'entries'}`;
      return issue.inclusive === false ? `must be less than ${max}` : `must be ${max} or less`;
    }
    case 'invalid_value':
      return issue.values.length === 1 ? `must be ${JSON.stringify(issue.values[0])}` : `must be one of ${issue.values.map((v) => JSON.stringify(v)).join(', ')}`;
    case 'invalid_union':
      return 'is not one of the allowed values';
    case 'unrecognized_keys':
      return `has unknown ${issue.keys.length === 1 ? 'field' : 'fields'} ${issue.keys.map((k) => `"${k}"`).join(', ')}`;
    case 'invalid_format':
      return 'has the wrong format';
    default:
      return undefined;
  }
}

z.config({ customError: plainSchemaIssue });
