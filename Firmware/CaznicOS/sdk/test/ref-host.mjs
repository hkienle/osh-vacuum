// ref-host.mjs – A reference host for the test vectors of code packages (M23 contract §2.7), on Node's WebAssembly:
// the "cz" imports with their argument checks (§2.5), a virtual clock and a scratch store. It covers I2C drivers and
// code logic, without metering; the device's runner (driver/drv_codevec.c) is the one that counts. Both must agree on
// what passes, which the integration run checks with caznic-tool driver test.

const CZ = { OK: 0, NACK: -1, BUS: -2, TIMEOUT: -3, REFUSED: -4, ARGS: -5, CHECK: -6, RANGE: -7, UNSUPPORTED: -8, NOSPACE: -9, NOT_FOUND: -10 };
const XFER_MAX = 256;
const STR_MAX = 256;
const TEXT_MAX = 32;
const LOG_MAX = 96;
const DELAY_MAX_US = 20000;
const STORE_MAX = 1024;
const KEY = /^[a-z0-9_]{1,15}$/;

/** A trap requested by an import; ends the call like a wasm trap. */
class HostTrap extends Error {}

function hex(bytes) {
  return [...bytes].map((b) => b.toString(16).toUpperCase().padStart(2, '0')).join(' ');
}

/** A transcript line: kind (w, r), address (-1 = the node's), bytes and a mask (?? matches anything). */
function parseLine(text) {
  const m = /^([wr])(?:@(?:0x)?([0-9A-Fa-f]{2}))?((?: (?:[0-9A-Fa-f]{2}|\?\?))*)$/.exec(text);
  if (!m) return null;
  const bytes = [];
  const mask = [];
  for (const tok of m[3].trim().split(' ').filter(Boolean)) {
    bytes.push(tok === '??' ? 0 : parseInt(tok, 16));
    mask.push(tok === '??' ? 0 : 0xff);
  }
  return { kind: m[1], at: m[2] ? parseInt(m[2], 16) : -1, bytes, mask };
}

function utf8Cut(bytes, max) {
  let n = Math.min(bytes.length, max);
  // Back off to the start of a UTF-8 sequence if the cut falls inside one.
  if (n < bytes.length) while (n > 0 && (bytes[n] & 0xc0) === 0x80) n--;
  return bytes.subarray(0, n);
}

function colorOf(v) {
  if (typeof v === 'string' && /^#[0-9A-Fa-f]{6}$/.test(v)) return parseInt(v.slice(1), 16);
  return Number(v) >>> 0;
}

function numberOf(port, v) {
  if (typeof v === 'boolean') return v ? 1 : 0;
  if (port?.type === 'color') return colorOf(v);
  return Number(v);
}

/** The host side of one instance: ports, parameters, store, clock and the transcript of the running phase. */
class Host {
  constructor(manifest, params) {
    this.m = manifest;
    this.inputs = (manifest.inputs ?? []).map((p) => {
      const v = numberOf(p, p.default ?? 0);
      return { port: p, value: v, valid: true, last: v };
    });
    this.outputs = (manifest.outputs ?? []).map((p) => ({ port: p, valid: false, value: p.type === 'text' ? '' : 0 }));
    this.params = (manifest.params ?? []).map((p) => ({ def: p, value: params?.[p.id] ?? p.default }));
    this.store = new Map();
    this.clockUs = 0n;
    this.log = [];
    this.addr = manifest.i2c?.addr?.[0] ? parseInt(manifest.i2c.addr[0], 16) : -1;
    this.aux = (manifest.i2c?.aux ?? []).map((a) => parseInt(a, 16));
    this.script = null;
    this.armed = true;
    this.memory = null;
  }

  // ---------------------------------------------------------------- memory

  view(name, ptr, len) {
    const buf = new Uint8Array(this.memory.buffer);
    if (ptr < 0 || len < 0 || ptr + len > buf.length) throw new HostTrap(`cz_${name}: pointer out of range`);
    return buf.subarray(ptr, ptr + len);
  }

  /** A terminated string of at most STR_MAX bytes; null when unterminated within that or the memory. */
  string(name, ptr) {
    const buf = new Uint8Array(this.memory.buffer);
    if (ptr < 0 || ptr >= buf.length) throw new HostTrap(`cz_${name}: pointer out of range`);
    const end = Math.min(buf.length, ptr + STR_MAX);
    const nul = buf.subarray(ptr, end).indexOf(0);
    return nul < 0 ? { bytes: buf.subarray(ptr, end), terminated: false } : { bytes: buf.subarray(ptr, ptr + nul), terminated: true };
  }

  // ---------------------------------------------------------------- transcript

  fail(what, bytes) {
    const s = this.script;
    if (!s.failed) s.failed = `${s.phase}: line ${s.line + 1}: ${what}${bytes?.length ? ` ${hex(bytes)}` : ''}`;
  }

  takeLine(kind, at, bytes) {
    const s = this.script;
    const want = at < 0 ? this.addr : at;
    if (s.failed) return null;
    if (s.line >= s.lines.length) {
      this.fail(`transcript ended, driver ${kind === 'w' ? 'wrote' : 'reads'}`, bytes);
      return null;
    }
    const l = parseLine(s.lines[s.line]);
    if (!l) {
      this.fail('malformed transcript line');
      return null;
    }
    const lineAddr = l.at < 0 ? this.addr : l.at;
    if (l.kind !== kind || lineAddr !== want) {
      const addr = `0x${want.toString(16).toUpperCase().padStart(2, '0')}`;
      this.fail(`expected "${s.lines[s.line]}", driver ${kind === 'w' ? 'wrote to' : 'reads from'} ${addr}`, bytes);
      return null;
    }
    s.line++;
    return l;
  }

  takeWrite(at, w) {
    const l = this.takeLine('w', at, w);
    if (!l) return false;
    const same = l.bytes.length === w.length && w.every((b, k) => (b & l.mask[k]) === (l.bytes[k] & l.mask[k]));
    if (!same) {
      this.script.line--;
      this.fail(`expected "${this.script.lines[this.script.line]}", driver wrote`, w);
      return false;
    }
    return true;
  }

  takeRead(at, r) {
    const l = this.takeLine('r', at, null);
    if (!l) return false;
    if (l.bytes.length !== r.length) {
      this.script.line--;
      this.fail(`driver reads ${r.length} bytes, the transcript line has ${l.bytes.length}`);
      return false;
    }
    r.set(l.bytes);
    return true;
  }

  /** One I2C exchange against the transcript: a write line (wn > 0), then a read line (rn > 0). */
  i2c(name, at, wp, wn, rp, rn) {
    if (wn > XFER_MAX || rn > XFER_MAX) return CZ.ARGS;
    if (this.m.bus !== 'i2c') return CZ.UNSUPPORTED;
    const w = wn ? this.view(name, wp, wn) : new Uint8Array();
    const r = rn ? this.view(name, rp, rn) : null;
    if (!this.script) throw new Error(`cz_${name} outside a phase`);
    if (wn && !this.takeWrite(at, w)) return CZ.NACK;
    if (rn && !this.takeRead(at, r)) return CZ.NACK;
    return CZ.OK;
  }

  // ---------------------------------------------------------------- imports

  imports() {
    const port = (list, name, p) => {
      if (!Number.isInteger(p) || p < 0 || p >= list.length) throw new HostTrap(`cz_${name}: no port ${p}`);
      return list[p];
    };
    const input = (name, p) => {
      const i = port(this.inputs, name, p);
      if (i.valid) return i.value;
      const safe = this.m.safe?.[i.port.id];
      return safe !== undefined ? numberOf(i.port, safe) : i.last;
    };
    const out = (name, p, kind, value) => {
      const o = port(this.outputs, name, p);
      if (kind !== 'invalid' && o.port.type !== kind) throw new HostTrap(`cz_${name}: output ${o.port.id} is ${o.port.type}`);
      if (kind === 'invalid' || (kind === 'num' && !Number.isFinite(value))) o.valid = false;
      else {
        o.valid = true;
        o.value = value;
      }
    };
    const param = (name, i) => {
      if (!Number.isInteger(i) || i < 0 || i >= this.params.length) throw new HostTrap(`cz_${name}: no parameter ${i}`);
      return this.params[i];
    };
    const unsupported = () => CZ.UNSUPPORTED;
    return {
      i2c_write: (d, n) => (n < 1 ? CZ.ARGS : this.i2c('i2c_write', -1, d, n, 0, 0)),
      i2c_read: (d, n) => (n < 1 ? CZ.ARGS : this.i2c('i2c_read', -1, 0, 0, d, n)),
      i2c_write_read: (w, wn, r, rn) => (wn < 1 || rn < 0 ? CZ.ARGS : this.i2c('i2c_write_read', -1, w, wn, r, rn)),
      i2c_aux: (addr, w, wn, r, rn) => {
        if (wn + rn === 0) return CZ.ARGS;
        if (!this.aux.includes(addr & 0xff)) return this.m.bus === 'i2c' ? CZ.REFUSED : CZ.UNSUPPORTED;
        return this.i2c('i2c_aux', addr & 0xff, w, wn, r, rn);
      },
      // SPI and UART transcripts are left to the device's runner.
      spi_transfer: unsupported,
      uart_write: unsupported,
      uart_read: unsupported,
      uart_available: unsupported,
      in: (p) => input('in', p),
      in_bool: (p) => (input('in_bool', p) !== 0 ? 1 : 0),
      in_color: (p) => colorOf(input('in_color', p)) | 0,
      in_valid: (p) => (port(this.inputs, 'in_valid', p).valid ? 1 : 0),
      out: (p, v) => out('out', p, 'num', v),
      out_bool: (p, b) => out('out_bool', p, 'bool', b !== 0),
      out_color: (p, c) => out('out_color', p, 'color', c >>> 0),
      out_text: (p, s) => {
        const str = this.string('out_text', s);
        if (!str.terminated) throw new HostTrap('cz_out_text: unterminated text');
        out('out_text', p, 'text', new TextDecoder().decode(utf8Cut(str.bytes, TEXT_MAX - 1)));
      },
      out_invalid: (p) => out('out_invalid', p, 'invalid'),
      param: (i) => {
        const p = param('param', i);
        if (p.def.type === 'text') throw new HostTrap(`cz_param: ${p.def.id} is text`);
        return numberOf(p.def, p.value);
      },
      param_text: (i, buf, n) => {
        const p = param('param_text', i);
        let text;
        if (p.def.type === 'text') text = String(p.value);
        else if (p.def.type === 'enum') text = p.def.options?.find((o) => o.v === p.value)?.label ?? '';
        else throw new HostTrap(`cz_param_text: ${p.def.id} is ${p.def.type}`);
        const bytes = new TextEncoder().encode(text);
        if (n > 0) {
          const dst = this.view('param_text', buf, n);
          const cut = utf8Cut(bytes, n - 1);
          dst.set(cut);
          dst[cut.length] = 0;
        }
        return bytes.length;
      },
      micros: () => this.clockUs,
      millis: () => Number((this.clockUs / 1000n) & 0xffffffffn) | 0,
      delay_us: (us) => {
        this.clockUs += BigInt(Math.min(us >>> 0, DELAY_MAX_US));
      },
      armed: () => (this.armed ? 1 : 0),
      log: (s) => {
        const str = this.string('log', s);
        const text = new TextDecoder().decode(utf8Cut(str.bytes, LOG_MAX - 1));
        this.log.push(text.replace(/[\u0000-\u001f\u007f]/g, '?'));
      },
      store_get: (k, buf, n) => {
        const key = this.string('store_get', k);
        const name = new TextDecoder().decode(key.bytes);
        if (!key.terminated || !KEY.test(name)) return CZ.ARGS;
        const v = this.store.get(name);
        if (!v) return CZ.NOT_FOUND;
        if (n > 0) this.view('store_get', buf, Math.min(n, v.length)).set(v.subarray(0, Math.min(n, v.length)));
        return v.length;
      },
      store_set: (k, buf, n) => {
        const key = this.string('store_set', k);
        const name = new TextDecoder().decode(key.bytes);
        if (!key.terminated || !KEY.test(name) || n < 0) return CZ.ARGS;
        let used = 0;
        for (const [other, v] of this.store) if (other !== name) used += v.length;
        if (used + n > STORE_MAX) return CZ.NOSPACE;
        this.store.set(name, this.view('store_set', buf, n).slice());
        return CZ.OK;
      },
    };
  }
}

/** A fresh instance of the module with its host. */
async function instantiate(module, manifest, params) {
  const host = new Host(manifest, params);
  const instance = await WebAssembly.instantiate(module, { cz: host.imports() });
  host.memory = instance.exports.memory;
  return { host, exports: instance.exports };
}

/** Calls drv_<fn>; returns null on success, else a message. */
function call(inst, fn) {
  const f = inst.exports[`drv_${fn}`];
  if (typeof f !== 'function') return `the package has no drv_${fn}`;
  let rc;
  try {
    rc = f();
  } catch (e) {
    if (e instanceof HostTrap || e instanceof WebAssembly.RuntimeError) return `drv_${fn}: trap: ${e.message}`;
    throw e;
  }
  return fn !== 'stop' && rc < 0 ? `drv_${fn}: returned ${rc}` : null;
}

/** Runs one phase against its transcript; null on success, else the message. */
function phase(inst, name, fn, lines, before) {
  const h = inst.host;
  h.script = { phase: name, lines: lines ?? [], line: 0, failed: null };
  try {
    if (before) before();
    const err = h.script.failed ? null : fn ? call(inst, fn) : null;
    if (h.script.failed) return h.script.failed;
    if (err) return `${name}: ${err}`;
    if (h.script.line < h.script.lines.length) {
      return `${name}: line ${h.script.line + 1} "${h.script.lines[h.script.line]}" was not used`;
    }
    return null;
  } finally {
    h.script = null;
  }
}

function checkExpect(host, expect, prefix = '') {
  for (const [id, want] of Object.entries(expect ?? {})) {
    const o = host.outputs.find((x) => x.port.id === id);
    if (!o) return `${prefix}expect: "${id}" is not an output`;
    let ok;
    if (want === null) ok = !o.valid;
    else if (typeof want === 'boolean') ok = o.valid && (o.value !== 0 && o.value !== false) === want;
    else if (typeof want === 'string') ok = o.valid && o.value === want;
    else {
      const [v, tol] = Array.isArray(want) ? want : [want, 0];
      const slack = tol + 1e-9 * Math.max(1, Math.abs(v));
      ok = o.valid && typeof o.value === 'number' && Math.abs(o.value - v) <= slack;
    }
    if (!ok) {
      const is = !o.valid ? 'invalid' : typeof o.value === 'string' ? JSON.stringify(o.value) : String(o.value);
      return `${prefix}${id} is ${is}, expected ${JSON.stringify(want)}`;
    }
  }
  return null;
}

/** The host's own safe bytes: actuator.safe templates of plain hex (templates with expressions are the device's). */
function sendSafeBytes(inst) {
  const h = inst.host;
  for (const t of h.m.actuator?.safe ?? []) {
    if (/[{}]/.test(t)) throw new Error('safe templates with expressions need the device runner');
    const w = new Uint8Array(t.trim().split(/\s+/).map((b) => parseInt(b, 16)));
    if (!h.takeWrite(-1, w)) return;
  }
}

async function driverVector(module, manifest, vec) {
  const inst = await instantiate(module, manifest, vec.params);
  const h = inst.host;
  for (const [id, v] of Object.entries(vec.inputs ?? {})) {
    const i = h.inputs.find((x) => x.port.id === id);
    if (!i) return `inputs: "${id}" is not an input`;
    i.value = i.last = numberOf(i.port, v);
  }
  if ('detect' in vec) {
    const err = phase(inst, 'detect', 'detect', vec.detect);
    if (err) return err;
  }
  let err = phase(inst, 'init', 'init', vec.init ?? []);
  if (err) return err;
  if ('write' in vec && (err = phase(inst, 'write', 'write', vec.write))) return err;
  if ('poll' in vec && (err = phase(inst, 'poll', 'poll', vec.poll))) return err;
  if ((err = checkExpect(h, vec.expect))) return err;
  if ('safe' in vec) {
    h.armed = false;
    const fn = typeof inst.exports.drv_safe === 'function' ? 'safe' : null;
    if ((err = phase(inst, 'safe', fn, vec.safe, () => sendSafeBytes(inst)))) return err;
  }
  return null;
}

async function logicVector(module, manifest, vec) {
  const inst = await instantiate(module, manifest, vec.params);
  const h = inst.host;
  const periodUs = BigInt(manifest.period_ms) * 1000n;
  let err = call(inst, 'init');
  if (err) return `init: ${err}`;
  let k = 0;
  for (const step of vec.steps ?? []) {
    k++;
    let changed = k === 1;
    for (const [id, v] of Object.entries(step.inputs ?? {})) {
      const i = h.inputs.find((x) => x.port.id === id);
      if (!i) return `step ${k}: "${id}" is not an input`;
      if (v === null) {
        changed ||= i.valid;
        i.valid = false;
        continue;
      }
      const n = numberOf(i.port, v);
      changed ||= !i.valid || i.value !== n;
      i.value = i.last = n;
      i.valid = true;
    }
    if (changed && typeof inst.exports.drv_write === 'function' && (err = call(inst, 'write'))) return `step ${k}: ${err}`;
    if (!Number.isInteger(step.after_ms) || step.after_ms % manifest.period_ms) {
      return `step ${k}: after_ms must be a multiple of period_ms (${manifest.period_ms})`;
    }
    for (let n = step.after_ms / manifest.period_ms; n > 0; n--) {
      h.clockUs += periodUs;
      if ((err = call(inst, 'poll'))) return `step ${k}: ${err}`;
    }
    if ((err = checkExpect(h, step.expect, `step ${k}: `))) return err;
  }
  return null;
}

/**
 * Runs every test vector of a package on its module.
 * @param {Record<string, any>} manifest
 * @param {Uint8Array} wasm
 * @returns {Promise<{name: string, pass: boolean, msg: string}[]>}
 */
export async function runVectors(manifest, wasm) {
  const module = await WebAssembly.compile(wasm);
  const out = [];
  for (const vec of manifest.tests ?? []) {
    const msg = manifest.bus === 'none' ? await logicVector(module, manifest, vec) : await driverVector(module, manifest, vec);
    out.push({ name: vec.name ?? '(unnamed)', pass: !msg, msg: msg ?? '' });
  }
  return out;
}

/** One fresh instance for direct calls in tests: {host, exports}. */
export function instantiatePackage(wasm, manifest, params) {
  return WebAssembly.compile(wasm).then((module) => instantiate(module, manifest, params));
}

export { CZ };
