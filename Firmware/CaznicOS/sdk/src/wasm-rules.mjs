// wasm-rules.mjs – The module rules R1–R6 of the M23 contract (§2.4): what the device's VM accepts. The SDK runs them
// on every module it builds and refuses to write one that breaks them; the VM checks the same rules at load (R7, the
// cz_abi() call, only runs there).

/** Largest module the device takes (kVmWasmMax). */
export const WASM_MAX = 196608;

/** The "cz" imports and their wasm types, "params>results" with i = i32, I = i64, f = f32. */
export const IMPORT_TYPES = Object.freeze({
  i2c_write: 'ii>i',
  i2c_read: 'ii>i',
  i2c_write_read: 'iiii>i',
  i2c_aux: 'iiiii>i',
  spi_transfer: 'iiii>i',
  uart_write: 'ii>i',
  uart_read: 'iii>i',
  uart_available: '>i',
  in: 'i>f',
  in_bool: 'i>i',
  in_color: 'i>i',
  in_valid: 'i>i',
  out: 'if>',
  out_bool: 'ii>',
  out_color: 'ii>',
  out_text: 'ii>',
  out_invalid: 'i>',
  param: 'i>f',
  param_text: 'iii>i',
  micros: '>I',
  millis: '>i',
  delay_us: 'i>',
  armed: '>i',
  log: 'i>',
  store_get: 'iii>i',
  store_set: 'iii>i',
});

/** Exports the host calls, with their types; the first three are required. */
export const EXPORT_TYPES = Object.freeze({
  cz_abi: '>i',
  drv_init: '>i',
  drv_poll: '>i',
  drv_detect: '>i',
  drv_write: '>i',
  drv_safe: '>i',
  drv_stop: '>',
});

const REQUIRED_EXPORTS = ['cz_abi', 'drv_init', 'drv_poll'];

const VALTYPES = { 0x7f: 'i', 0x7e: 'I', 0x7d: 'f', 0x7c: 'F' };

class ParseError extends Error {
  constructor(rule, msg) {
    super(msg);
    this.rule = rule;
  }
}

/** A cursor over the module bytes; every read checks the end. */
class Reader {
  constructor(bytes, start = 0, end = bytes.length) {
    this.b = bytes;
    this.p = start;
    this.end = end;
  }
  byte() {
    if (this.p >= this.end) throw new ParseError('R1', 'module is cut off');
    return this.b[this.p++];
  }
  u32() {
    let v = 0;
    let shift = 0;
    for (;;) {
      const x = this.byte();
      v += (x & 0x7f) * 2 ** shift;
      if (!(x & 0x80)) break;
      shift += 7;
      if (shift > 28) throw new ParseError('R1', 'malformed LEB128 number');
    }
    if (v > 0xffffffff) throw new ParseError('R1', 'malformed LEB128 number');
    return v;
  }
  /** A signed LEB128 of at most `bits` bits; only its length matters here. */
  sleb(bits) {
    const max = Math.ceil(bits / 7);
    for (let k = 0; k < max; k++) if (!(this.byte() & 0x80)) return;
    throw new ParseError('R1', 'malformed LEB128 number');
  }
  skip(n) {
    if (this.p + n > this.end) throw new ParseError('R1', 'module is cut off');
    this.p += n;
  }
  name() {
    const n = this.u32();
    this.skip(n);
    return new TextDecoder().decode(this.b.subarray(this.p - n, this.p));
  }
  done() {
    return this.p >= this.end;
  }
}

function valtype(r) {
  const t = r.byte();
  if (VALTYPES[t]) return VALTYPES[t];
  if (t === 0x7b) throw new ParseError('R6', 'SIMD (v128) is not allowed');
  if (t === 0x70 || t === 0x6f) throw new ParseError('R6', 'reference types are not allowed');
  throw new ParseError('R1', `unknown value type 0x${t.toString(16)}`);
}

function limits(r) {
  const flags = r.byte();
  if (flags > 3) throw new ParseError('R3', `unknown limits flags 0x${flags.toString(16)}`);
  const min = r.u32();
  const max = flags & 1 ? r.u32() : undefined;
  return { shared: (flags & 2) !== 0, min, max };
}

function constExpr(r) {
  // MVP constant expressions: one const or global.get, then end.
  const op = r.byte();
  if (op === 0x41) r.sleb(32);
  else if (op === 0x42) r.sleb(64);
  else if (op === 0x43) r.skip(4);
  else if (op === 0x44) r.skip(8);
  else if (op === 0x23) r.u32();
  else if (op === 0xd0 || op === 0xd2) throw new ParseError('R6', 'reference types are not allowed');
  else throw new ParseError('R6', `constant expression op 0x${op.toString(16)} is not allowed`);
  if (r.byte() !== 0x0b) throw new ParseError('R6', 'extended constant expressions are not allowed');
}

const BULK_NAMES = {
  8: 'memory.init',
  9: 'data.drop',
  10: 'memory.copy',
  11: 'memory.fill',
  12: 'table.init',
  13: 'elem.drop',
  14: 'table.copy',
  15: 'table.grow',
  16: 'table.size',
  17: 'table.fill',
};

function blockType(r) {
  const t = r.byte();
  if (t === 0x40 || VALTYPES[t]) return;
  if (t === 0x7b) throw new ParseError('R6', 'SIMD (v128) is not allowed');
  if (t === 0x70 || t === 0x6f) throw new ParseError('R6', 'reference types are not allowed');
  throw new ParseError('R6', 'multi-value blocks are not allowed');
}

/**
 * Walks one function body and refuses everything beyond MVP except sign extension, mutable globals and the
 * non-trapping float-to-int conversions (R6).
 */
function checkBody(r) {
  const groups = r.u32();
  for (let k = 0; k < groups; k++) {
    r.u32();
    valtype(r);
  }
  while (!r.done()) {
    const op = r.byte();
    if (op <= 0x01 || op === 0x05 || op === 0x0b || op === 0x0f || op === 0x1a || op === 0x1b) continue;
    if (op >= 0x02 && op <= 0x04) blockType(r);
    else if (op === 0x0c || op === 0x0d || op === 0x10 || (op >= 0x20 && op <= 0x24)) r.u32();
    else if (op === 0x0e) {
      const n = r.u32();
      for (let k = 0; k <= n; k++) r.u32();
    } else if (op === 0x11) {
      r.u32();
      if (r.byte() !== 0x00) throw new ParseError('R6', 'call_indirect with a table index (reference types) is not allowed');
    } else if (op >= 0x28 && op <= 0x3e) {
      r.u32();
      r.u32();
    } else if (op === 0x3f || op === 0x40) {
      if (r.byte() !== 0x00) throw new ParseError('R6', 'multiple memories are not allowed');
    } else if (op === 0x41) r.sleb(32);
    else if (op === 0x42) r.sleb(64);
    else if (op === 0x43) r.skip(4);
    else if (op === 0x44) r.skip(8);
    else if (op >= 0x45 && op <= 0xc4) continue; // numeric MVP ops, then sign extension (0xC0–0xC4)
    else if (op === 0xfc) {
      const sub = r.u32();
      if (sub > 7) {
        const what = BULK_NAMES[sub];
        throw new ParseError('R6', what ? `bulk-memory instruction ${what} is not allowed` : `instruction 0xFC ${sub} is not allowed`);
      }
    } else if (op === 0xfd) throw new ParseError('R6', 'SIMD instructions are not allowed');
    else if (op === 0xfe) throw new ParseError('R6', 'atomic instructions are not allowed');
    else if (op === 0x1c || op === 0x25 || op === 0x26 || (op >= 0xd0 && op <= 0xd6)) {
      throw new ParseError('R6', 'reference types are not allowed');
    } else if (op === 0x12 || op === 0x13) throw new ParseError('R6', 'tail calls are not allowed');
    else throw new ParseError('R6', `instruction 0x${op.toString(16).padStart(2, '0')} is not allowed`);
  }
}

/**
 * Checks a module against R1–R6.
 * @param {Uint8Array} bytes
 * @returns {{ok: boolean, problems: {rule: string, msg: string}[], imports: string[], exports: string[]}}
 */
export function checkModule(bytes) {
  const problems = [];
  const imports = [];
  const exports = [];
  const add = (rule, msg) => problems.push({ rule, msg });
  const result = () => ({ ok: problems.length === 0, problems, imports, exports });

  if (!(bytes instanceof Uint8Array)) throw new TypeError('checkModule needs a Uint8Array');
  if (bytes.length < 8 || bytes[0] !== 0 || bytes[1] !== 0x61 || bytes[2] !== 0x73 || bytes[3] !== 0x6d) {
    add('R1', 'not a wasm module (no \\0asm magic)');
    return result();
  }
  if (bytes[4] !== 1 || bytes[5] || bytes[6] || bytes[7]) add('R1', 'wasm version must be 1');
  if (bytes.length > WASM_MAX) add('R1', `module is ${bytes.length} bytes, more than ${WASM_MAX}`);

  const types = [];
  const funcTypes = []; // type index per function, imports first
  let importedFuncs = 0;
  let memories = 0;
  let codeCount = null;
  let funcCount = 0;
  const exportList = [];
  try {
    const r = new Reader(bytes, 8);
    let lastId = 0;
    while (!r.done()) {
      const id = r.byte();
      const size = r.u32();
      const s = new Reader(bytes, r.p, r.p + size);
      r.skip(size);
      if (id !== 0) {
        if (id > 12) throw new ParseError('R1', `unknown section id ${id}`);
        if (id !== 12 && id <= lastId) throw new ParseError('R1', `section ${id} is out of order`);
        lastId = id === 12 ? lastId : id;
      }
      switch (id) {
        case 0:
          s.name(); // custom sections are ignored
          continue;
        case 1: {
          const n = s.u32();
          for (let k = 0; k < n; k++) {
            if (s.byte() !== 0x60) throw new ParseError('R1', 'malformed function type');
            const np = s.u32();
            let sig = '';
            for (let j = 0; j < np; j++) sig += valtype(s);
            sig += '>';
            const nr = s.u32();
            if (nr > 1) throw new ParseError('R6', 'multi-value results are not allowed');
            for (let j = 0; j < nr; j++) sig += valtype(s);
            types.push(sig);
          }
          break;
        }
        case 2: {
          const n = s.u32();
          for (let k = 0; k < n; k++) {
            const mod = s.name();
            const field = s.name();
            const kind = s.byte();
            const label = `${mod}.${field}`;
            if (kind === 0) {
              const ti = s.u32();
              funcTypes.push(ti);
              importedFuncs++;
              imports.push(label);
              if (mod !== 'cz' || !(field in IMPORT_TYPES)) add('R4', `unknown import ${label}`);
              else if (types[ti] !== IMPORT_TYPES[field]) add('R4', `import ${label}: wrong type`);
            } else {
              const what = ['function', 'table', 'memory', 'global'][kind] ?? 'unknown';
              if (kind === 1) {
                s.byte();
                limits(s);
              } else if (kind === 2) limits(s);
              else if (kind === 3) {
                valtype(s);
                s.byte();
              } else throw new ParseError('R1', `unknown import kind ${kind}`);
              add(kind === 2 ? 'R3' : 'R4', `${what} import ${label} is not allowed`);
            }
          }
          break;
        }
        case 3: {
          const n = s.u32();
          for (let k = 0; k < n; k++) funcTypes.push(s.u32());
          funcCount = n;
          break;
        }
        case 4: {
          const n = s.u32();
          if (n > 1) add('R6', 'more than one table (reference types) is not allowed');
          for (let k = 0; k < n; k++) {
            const t = s.byte();
            if (t !== 0x70) throw new ParseError('R6', 'reference types are not allowed');
            limits(s);
          }
          break;
        }
        case 5: {
          const n = s.u32();
          memories += n;
          for (let k = 0; k < n; k++) {
            const m = limits(s);
            if (m.shared) add('R3', 'shared memory is not allowed');
            if (m.max === undefined) add('R3', 'memory must have a maximum (min = max = 2 pages)');
            else if (m.min !== 2 || m.max !== 2) add('R3', `memory must be exactly 2 pages (min ${m.min}, max ${m.max})`);
          }
          break;
        }
        case 6: {
          const n = s.u32();
          for (let k = 0; k < n; k++) {
            valtype(s);
            s.byte();
            constExpr(s);
          }
          break;
        }
        case 7: {
          const n = s.u32();
          for (let k = 0; k < n; k++) {
            const name = s.name();
            const kind = s.byte();
            const index = s.u32();
            exportList.push({ name, kind, index });
          }
          break;
        }
        case 8:
          add('R2', 'start function not allowed');
          break;
        case 9: {
          const n = s.u32();
          for (let k = 0; k < n; k++) {
            const flags = s.u32();
            if (flags !== 0) throw new ParseError('R6', 'element segments beyond MVP (bulk memory, reference types) are not allowed');
            constExpr(s);
            const m = s.u32();
            for (let j = 0; j < m; j++) s.u32();
          }
          break;
        }
        case 10: {
          const n = s.u32();
          codeCount = n;
          for (let k = 0; k < n; k++) {
            const size2 = s.u32();
            const body = new Reader(bytes, s.p, s.p + size2);
            s.skip(size2);
            checkBody(body);
          }
          break;
        }
        case 11: {
          const n = s.u32();
          for (let k = 0; k < n; k++) {
            const flags = s.u32();
            if (flags !== 0) throw new ParseError('R6', 'passive data segments (bulk memory) are not allowed');
            constExpr(s);
            s.skip(s.u32());
          }
          break;
        }
        case 12:
          add('R2', 'data count section not allowed');
          break;
      }
      if (id !== 8 && id !== 12 && !s.done()) throw new ParseError('R1', `section ${id} has trailing bytes`);
    }
  } catch (e) {
    if (!(e instanceof ParseError)) throw e;
    add(e.rule, e.message);
    return result();
  }
  if ((codeCount ?? 0) !== funcCount) add('R1', 'function and code sections do not match');
  if (memories === 0 && !problems.some((p) => p.rule === 'R3')) add('R3', 'module defines no memory (needs exactly 2 pages)');
  if (memories > 1) add('R3', 'more than one memory');

  const seen = new Set();
  for (const e of exportList) {
    if (!(e.name in EXPORT_TYPES)) continue; // other exports, for example "memory", are ignored
    seen.add(e.name);
    exports.push(e.name);
    if (e.kind !== 0) {
      add('R5', `export ${e.name} must be a function`);
      continue;
    }
    const ti = funcTypes[e.index];
    if (e.index < importedFuncs) add('R5', `export ${e.name} must be defined by the module, not imported`);
    else if (ti === undefined || types[ti] !== EXPORT_TYPES[e.name]) add('R5', `export ${e.name}: wrong type`);
  }
  for (const name of REQUIRED_EXPORTS) if (!seen.has(name)) add('R5', `missing export ${name}`);
  exports.sort();
  return result();
}
