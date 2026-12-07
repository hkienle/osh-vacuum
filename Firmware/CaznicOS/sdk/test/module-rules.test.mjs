// module-rules.test.mjs – R1–R6 (M23 contract §2.4): both examples pass, and small hand-made modules break one rule each.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';
import { checkModule } from '../src/index.mjs';

const examples = join(import.meta.dirname, '../examples');

// ------------------------------------------------------------------ a tiny assembler

const I32 = 0x7f;
const I64 = 0x7e;
const F32 = 0x7d;

function u32(n) {
  const out = [];
  do {
    let b = n & 0x7f;
    n >>>= 7;
    if (n) b |= 0x80;
    out.push(b);
  } while (n);
  return out;
}
const vec = (items) => [...u32(items.length), ...items.flat()];
const str = (s) => vec([...new TextEncoder().encode(s)]);
const section = (id, body) => [id, ...u32(body.length), ...body];
const funcType = (params, results) => [0x60, ...vec(params), ...vec(results)];

/**
 * A module from parts; the defaults make a valid driver: cz_abi, drv_init, drv_poll, 2 pages of memory.
 * Bodies are the instructions of each function, without locals and the final end.
 */
function module({
  types = [funcType([], [I32])],
  imports = [],
  funcs = [0, 0, 0],
  memory = [0x01, 2, 2],
  exports = [['cz_abi', 0, 0], ['drv_init', 0, 1], ['drv_poll', 0, 2]],
  start,
  dataCount,
  bodies,
} = {}) {
  const importedFuncs = imports.filter((i) => i[2] === 0).length;
  const code = (bodies ?? funcs.map(() => [0x41, 0x00])).map((b) => vec([0x00, ...b, 0x0b]));
  const shift = (list) => list.map(([name, kind, index]) => [name, kind, kind === 0 ? index + importedFuncs : index]);
  return new Uint8Array([
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
    ...section(1, vec(types)),
    ...(imports.length ? section(2, vec(imports.map(([mod, field, kind, desc]) => [...str(mod), ...str(field), kind, ...desc]))) : []),
    ...section(3, vec(funcs.map((t) => u32(t)))),
    ...(memory ? section(5, vec([memory])) : []),
    ...section(7, vec(shift(exports).map(([name, kind, index]) => [...str(name), kind, ...u32(index)]))),
    ...(start !== undefined ? section(8, u32(start)) : []),
    ...(dataCount !== undefined ? section(12, u32(dataCount)) : []),
    ...section(10, vec(code)),
  ]);
}

function problems(bytes) {
  const r = checkModule(bytes);
  assert.equal(r.ok, r.problems.length === 0);
  return r.problems.map((p) => `${p.rule} ${p.msg}`);
}

// ------------------------------------------------------------------ tests

for (const id of ['demo_counter', 'demo_servo', 'pid']) {
  test(`${id}.wasm keeps every rule`, () => {
    const r = checkModule(new Uint8Array(readFileSync(join(examples, id, `${id}.wasm`))));
    assert.deepEqual(r.problems, []);
    assert.ok(r.ok);
    assert.ok(r.imports.every((i) => i.startsWith('cz.')));
    for (const e of ['cz_abi', 'drv_init', 'drv_poll']) assert.ok(r.exports.includes(e));
  });
}

test('the assembler makes a valid module', async () => {
  const bytes = module();
  assert.deepEqual(problems(bytes), []);
  await WebAssembly.compile(bytes); // and the engine agrees it is wasm
});

test('R1: what is not a module', () => {
  assert.deepEqual(problems(new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8])), ['R1 not a wasm module (no \\0asm magic)']);
  assert.deepEqual(problems(module().subarray(0, 20)), ['R1 module is cut off']);
  const big = new Uint8Array(196609);
  big.set(module());
  assert.ok(problems(big).includes('R1 module is 196609 bytes, more than 196608'));
});

test('R2: no start function, no data count section', () => {
  assert.deepEqual(problems(module({ start: 0 })), ['R2 start function not allowed']);
  assert.deepEqual(problems(module({ dataCount: 0 })), ['R2 data count section not allowed']);
});

test('R3: exactly two pages, own and not shared', () => {
  assert.deepEqual(problems(module({ memory: [0x01, 1, 2] })), ['R3 memory must be exactly 2 pages (min 1, max 2)']);
  assert.deepEqual(problems(module({ memory: [0x01, 2, 3] })), ['R3 memory must be exactly 2 pages (min 2, max 3)']);
  assert.deepEqual(problems(module({ memory: [0x00, 2] })), ['R3 memory must have a maximum (min = max = 2 pages)']);
  assert.ok(problems(module({ memory: [0x03, 2, 2] })).includes('R3 shared memory is not allowed'));
  assert.deepEqual(problems(module({ memory: null })), ['R3 module defines no memory (needs exactly 2 pages)']);
  const imported = module({ memory: null, imports: [['cz', 'memory', 2, [0x01, 2, 2]]] });
  assert.ok(problems(imported).includes('R3 memory import cz.memory is not allowed'));
});

test('R4: only the cz imports, with their exact types', () => {
  const types = [funcType([], [I32]), funcType([I32], [F32]), funcType([I32], [I32]), funcType([], [I64])];
  const withImport = (mod, field, type) => module({ types, imports: [[mod, field, 0, u32(type)]] });
  assert.deepEqual(problems(withImport('cz', 'in', 1)), []);
  assert.deepEqual(problems(withImport('cz', 'micros', 3)), []);
  assert.deepEqual(problems(withImport('env', 'in', 1)), ['R4 unknown import env.in']);
  assert.deepEqual(problems(withImport('cz', 'printf', 1)), ['R4 unknown import cz.printf']);
  assert.deepEqual(problems(withImport('cz', 'in', 2)), ['R4 import cz.in: wrong type']);
  assert.deepEqual(problems(withImport('cz', 'micros', 0)), ['R4 import cz.micros: wrong type']);
  const global = module({ imports: [['cz', 'g', 3, [I32, 0x00]]] });
  assert.deepEqual(problems(global), ['R4 global import cz.g is not allowed']);
});

test('R5: the required exports, with their types', () => {
  assert.deepEqual(problems(module({ exports: [['cz_abi', 0, 0], ['drv_init', 0, 1]] })), ['R5 missing export drv_poll']);
  const types = [funcType([], [I32]), funcType([], [])];
  const wrong = module({ types, funcs: [0, 0, 1], exports: [['cz_abi', 0, 0], ['drv_init', 0, 1], ['drv_poll', 0, 2]] });
  assert.deepEqual(problems(wrong), ['R5 export drv_poll: wrong type']);
  const stop = module({ types, funcs: [0, 0, 0, 1], exports: [['cz_abi', 0, 0], ['drv_init', 0, 1], ['drv_poll', 0, 2], ['drv_stop', 0, 3]] });
  assert.deepEqual(problems(stop), []);
  const memoryAsAbi = module({ exports: [['cz_abi', 2, 0], ['drv_init', 0, 1], ['drv_poll', 0, 2]] });
  assert.deepEqual(problems(memoryAsAbi), ['R5 export cz_abi must be a function']);
  const extra = module({ funcs: [0, 0, 0, 0], exports: [['cz_abi', 0, 0], ['drv_init', 0, 1], ['drv_poll', 0, 2], ['helper', 0, 3]] });
  assert.deepEqual(problems(extra), [], 'exports the VM does not call are ignored');
});

test('R6: the instruction set of wasm 1.0 plus sign-ext and saturating conversions', () => {
  const body = (...ops) => module({ bodies: [ops, [0x41, 0x00], [0x41, 0x00]] });
  // Allowed: i32.extend8_s (0xC0), i32.trunc_sat_f32_s (0xFC 0).
  assert.deepEqual(problems(body(0x41, 0x05, 0xc0)), []);
  assert.deepEqual(problems(body(0x43, 0, 0, 0x80, 0x3f, 0xfc, 0x00)), []);
  // Not allowed.
  const copy = body(0x41, 0, 0x41, 0, 0x41, 0, 0xfc, 0x0a, 0x00, 0x00, 0x41, 0x00);
  assert.deepEqual(problems(copy), ['R6 bulk-memory instruction memory.copy is not allowed']);
  const fill = body(0x41, 0, 0x41, 0, 0x41, 0, 0xfc, 0x0b, 0x00, 0x41, 0x00);
  assert.deepEqual(problems(fill), ['R6 bulk-memory instruction memory.fill is not allowed']);
  assert.deepEqual(problems(body(0xfd, 0x0c)), ['R6 SIMD instructions are not allowed']);
  assert.deepEqual(problems(body(0xfe, 0x00)), ['R6 atomic instructions are not allowed']);
  assert.deepEqual(problems(body(0x12, 0x00)), ['R6 tail calls are not allowed']);
  assert.deepEqual(problems(body(0xd0, 0x70)), ['R6 reference types are not allowed']);
  const multi = module({ types: [funcType([], [I32]), funcType([], [I32, I32])] });
  assert.deepEqual(problems(multi), ['R6 multi-value results are not allowed']);
  // A block typed by a type index is multi-value too, even with one result.
  assert.deepEqual(problems(body(0x02, 0x00, 0x41, 0x01, 0x0b)), ['R6 multi-value blocks are not allowed']);
});
