/** M25 review fixes in the error texts: hints that fit the error, schema errors as sentences. */
import { describe, expect, it } from 'vitest';
import { z } from 'zod';
import { AppError, LINK_TIMEOUT_HINT } from './errors';

const firstMessage = (schema: z.ZodType, value: unknown) => {
  const result = schema.safeParse(value);
  return result.success ? undefined : result.error.issues[0]!.message;
};

describe('hints', () => {
  it('points bus and timeout errors of a module transfer at the module', () => {
    expect(new AppError('bus', 'NACK').hint).toMatch(/wiring, its power/);
    expect(new AppError('timeout', 'No reply').hint).toMatch(/^The module did not answer/);
    expect(LINK_TIMEOUT_HINT).toMatch(/Check the connection/);
  });

  it('adds the general bad_args hint only when the message does not say what is wrong', () => {
    expect(new AppError('bad_args', 'speed must be 0 to 100').hint).toBeUndefined();
    expect(new AppError('bad_args', 'This file is not a CaznicOS configuration.').hint).toBeUndefined();
    expect(new AppError('bad_args', 'Bad request').hint).toBe('A value was out of range or missing.');
    expect(new AppError('bad_args', 'speed must be 0 to 100', { hint: 'Own hint.' }).hint).toBe('Own hint.');
  });
});

describe('schema errors read as sentences', () => {
  it('says what a value must be', () => {
    expect(firstMessage(z.object({ a: z.number() }), {})).toBe('is missing');
    expect(firstMessage(z.object({ a: z.number() }), { a: 'x' })).toBe('must be a number');
    expect(firstMessage(z.number().min(3), 1)).toBe('must be 3 or more');
    expect(firstMessage(z.number().max(36), 40)).toBe('must be 36 or less');
    expect(firstMessage(z.string().min(1), '')).toBe('must not be empty');
    expect(firstMessage(z.array(z.number()).min(2), [1])).toBe('needs at least 2 entries');
    expect(firstMessage(z.enum(['a', 'b']), 'c')).toBe('must be one of "a", "b"');
    expect(firstMessage(z.strictObject({ a: z.number() }), { a: 1, b: 2 })).toBe('has unknown field "b"');
  });

  it('keeps a message the schema sets itself', () => {
    expect(firstMessage(z.number().min(3, 'needs three'), 1)).toBe('needs three');
  });
});
