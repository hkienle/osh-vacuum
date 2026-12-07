// vectors.test.mjs – the examples' checked-in modules against their own test vectors (M23 contract §2.7), on the JS
// reference host, and what makes a vector fail. No metering here: the endless-loop faults are the device's to catch.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { CZ, instantiatePackage, runVectors } from './ref-host.mjs';

const examples = join(import.meta.dirname, '../examples');

function example(id) {
  return {
    manifest: JSON.parse(readFileSync(join(examples, id, 'driver.json'), 'utf8')),
    wasm: new Uint8Array(readFileSync(join(examples, id, `${id}.wasm`))),
  };
}

/** Runs one changed copy of a package's first vector; returns its message. */
async function failing(id, change) {
  const { manifest, wasm } = example(id);
  const m = structuredClone(manifest);
  m.tests = [change(m.tests[0])];
  const [res] = await runVectors(m, wasm);
  assert.equal(res.pass, false, 'the changed vector must fail');
  return res.msg;
}

for (const id of ['demo_counter', 'demo_servo', 'pid']) {
  test(`${id}: every vector passes`, async () => {
    const { manifest, wasm } = example(id);
    const results = await runVectors(manifest, wasm);
    assert.equal(results.length, manifest.tests.length);
    for (const r of results) assert.deepEqual(r, { name: r.name, pass: true, msg: '' });
  });
}

test('demo_counter: logs its start and keeps the count in the store', async () => {
  const { manifest, wasm } = example('demo_counter');
  const { host, exports } = await instantiatePackage(wasm, manifest, {});
  assert.equal(exports.cz_abi(), 1);
  assert.equal(exports.drv_init(), CZ.OK);
  assert.deepEqual(host.log, ['demo_counter 1.0.0 started']);
  for (let k = 0; k < 5; k++) assert.equal(exports.drv_poll(), CZ.OK);
  exports.drv_stop();
  assert.equal(exports.drv_init(), CZ.OK);
  const last = host.outputs.find((o) => o.port.id === 'last');
  assert.deepEqual([last.valid, last.value], [true, 5]);
});

test('demo_counter: a text parameter reaches the label', async () => {
  const msg = await failing('demo_counter', (v) => ({ ...v, params: { gain: 2, prefix: 'k:' } }));
  assert.equal(msg, 'step 1: label is "k:3", expected "n=3"');
});

test('logic: wrong values, a range error and a trap', async () => {
  const counted = (expect) => (v) => ({ ...v, steps: [{ ...v.steps[0], expect }] });
  assert.equal(await failing('demo_counter', counted({ count: 4 })), 'step 1: count is 3, expected 4');
  assert.equal(await failing('demo_counter', counted({ out: [3.5, 0.25] })), 'step 1: out is 3, expected [3.5,0.25]');
  assert.equal(await failing('demo_counter', counted({ even: true })), 'step 1: even is false, expected true');
  assert.equal(await failing('demo_counter', counted({ last: 0 })), 'step 1: last is invalid, expected 0');
  assert.equal(await failing('demo_counter', counted({ nope: 1 })), 'step 1: expect: "nope" is not an output');
  const fault = (n) => (v) => ({ ...v, steps: [{ inputs: { fault: n }, after_ms: 20 }] });
  assert.equal(await failing('demo_counter', fault(4)), `step 1: drv_poll: returned ${CZ.RANGE}`);
  assert.match(await failing('demo_counter', fault(2)), /^step 1: drv_poll: trap: /);
  assert.equal(
    await failing('demo_counter', (v) => ({ ...v, steps: [{ after_ms: 30 }] })),
    'step 1: after_ms must be a multiple of period_ms (20)'
  );
});

test('i2c: a transcript must match and be used up', async () => {
  const servo = (change) => failing('demo_servo', (v) => ({ ...v, ...change(v) }));
  assert.equal(
    await servo(() => ({ write: ['w 06 00 00 34 01'] })),
    'write: line 1: expected "w 06 00 00 34 01", driver wrote 06 00 00 33 01'
  );
  assert.equal(await servo(() => ({ poll: ['w 00', 'r 20', 'w 00'] })), 'poll: line 3 "w 00" was not used');
  assert.equal(await servo(() => ({ poll: ['w 00'] })), 'poll: line 2: transcript ended, driver reads');
  assert.equal(await servo(() => ({ poll: ['w 00', 'r 20 00'] })), 'poll: line 2: driver reads 1 bytes, the transcript line has 2');
  assert.equal(await servo(() => ({ detect: ['w 02', 'r E3', 'w 05', 'r E0'] })), `detect: drv_detect: returned ${CZ.CHECK}`);
  assert.equal(await servo(() => ({ safe: ['w 00 10'] })), 'safe: line 1: expected "w 00 10", driver wrote FD 10');
  assert.equal(await servo(() => ({ expect: { mode1: 33 } })), 'mode1 is 32, expected 33');
  // ?? matches any byte.
  const { manifest, wasm } = example('demo_servo');
  const m = structuredClone(manifest);
  m.tests[0].write = ['w 06 00 00 ?? 01'];
  assert.deepEqual((await runVectors(m, wasm)).map((r) => r.pass), [true, true]);
});

test('i2c: a fault in drv_write fails the phase', async () => {
  const msg = await failing('demo_servo', (v) => ({ ...v, inputs: { angle: 90, fault: 2 } }));
  assert.match(msg, /^write: drv_write: trap: /);
});
