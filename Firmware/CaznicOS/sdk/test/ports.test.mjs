// ports.test.mjs – src/cz_ports.h: the exact text for both examples, and what the header cannot be made from.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { generatePortsHeader } from '../src/index.mjs';

const examples = join(import.meta.dirname, '../examples');
const manifest = (id) => JSON.parse(readFileSync(join(examples, id, 'driver.json'), 'utf8'));

const COUNTER = `// cz_ports.h – generated from driver.json by caznic-driver build; do not edit.
#pragma once
#define CZ_PACKAGE_ID "demo_counter"
#define CZ_PACKAGE_VERSION "1.0.0"
#define CZ_PERIOD_MS 20
#define CZ_NUM_IN 3
#define CZ_NUM_OUT 6
#define CZ_NUM_PARAM 2
#define CZ_IN_IN 0
#define CZ_IN_RESET 1
#define CZ_IN_FAULT 2
#define CZ_OUT_OUT 0
#define CZ_OUT_COUNT 1
#define CZ_OUT_LABEL 2
#define CZ_OUT_EVEN 3
#define CZ_OUT_WRITES 4
#define CZ_OUT_LAST 5
#define CZ_PARAM_GAIN 0
#define CZ_PARAM_PREFIX 1
`;

const SERVO = `// cz_ports.h – generated from driver.json by caznic-driver build; do not edit.
#pragma once
#define CZ_PACKAGE_ID "demo_servo"
#define CZ_PACKAGE_VERSION "1.0.0"
#define CZ_PERIOD_MS 100
#define CZ_NUM_IN 2
#define CZ_NUM_OUT 1
#define CZ_NUM_PARAM 2
#define CZ_IN_ANGLE 0
#define CZ_IN_FAULT 1
#define CZ_OUT_MODE1 0
#define CZ_PARAM_MIN_MS 0
#define CZ_PARAM_MAX_MS 1
`;

test('demo_counter header is exact and checked in', () => {
  assert.equal(generatePortsHeader(manifest('demo_counter')), COUNTER);
  assert.equal(readFileSync(join(examples, 'demo_counter/src/cz_ports.h'), 'utf8'), COUNTER);
});

test('demo_servo header is exact and checked in', () => {
  assert.equal(generatePortsHeader(manifest('demo_servo')), SERVO);
  assert.equal(readFileSync(join(examples, 'demo_servo/src/cz_ports.h'), 'utf8'), SERVO);
});

test('a package without ports or params still gets every count', () => {
  const text = generatePortsHeader({ id: 'bare', version: '0.1.0', period_ms: 10 });
  assert.match(text, /#define CZ_NUM_IN 0\n#define CZ_NUM_OUT 0\n#define CZ_NUM_PARAM 0\n$/);
});

test('refuses what the header cannot be made from', () => {
  const base = { id: 'ok_id', version: '1.0.0', period_ms: 20 };
  assert.throws(() => generatePortsHeader({ ...base, id: 'Bad' }), /"id"/);
  assert.throws(() => generatePortsHeader({ ...base, version: 1 }), /"version"/);
  assert.throws(() => generatePortsHeader({ ...base, period_ms: undefined }), /"period_ms"/);
  assert.throws(() => generatePortsHeader({ ...base, inputs: [{ id: 'Upper' }] }), /inputs\[0\]\.id/);
  assert.throws(() => generatePortsHeader({ ...base, outputs: {} }), /"outputs" must be an array/);
  assert.throws(() => generatePortsHeader(null), /object/);
});
