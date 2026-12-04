#!/usr/bin/env node
// check-drivers.mjs – CI gate for the bundled driver files and example configurations (PLAN §5.8):
//   drivers/*.json  JSON Schema, the device loader and every test vector (caznic-tool check-driver), id = file name,
//                   valid semver that was bumped when the file changed, a test vector with expectations (with outputs)
//                   or a write transcript (without)
//   configs/*.json  JSON Schema and the device validator (caznic-tool check-config)
//
//   node tools/check-drivers.mjs [--base <git ref>]   (default base HEAD; CI passes the target branch)
import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync, readdirSync } from 'node:fs';
import { basename, dirname, join, relative } from 'node:path';
import { fileURLToPath } from 'node:url';
import Ajv2020 from 'ajv/dist/2020.js';
import addFormats from 'ajv-formats';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');
const tool = join(root, 'sim/out/host/caznic-tool');
const semver = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(-[0-9A-Za-z.-]+)?$/;

/** Problems per file, printed at the end. */
const failures = new Map();
function fail(file, msg) {
  const list = failures.get(file) ?? [];
  list.push(msg);
  failures.set(file, list);
}

function listJson(dir) {
  const abs = join(root, dir);
  if (!existsSync(abs)) return [];
  return readdirSync(abs)
    .filter((f) => f.endsWith('.json'))
    .sort()
    .map((f) => join(abs, f));
}

function rel(file) {
  return relative(root, file);
}

function readJson(file) {
  try {
    return JSON.parse(readFileSync(file, 'utf8'));
  } catch (e) {
    fail(rel(file), `not valid JSON: ${e.message}`);
    return null;
  }
}

function buildTool() {
  execFileSync(join(root, 'sim/run-tests.sh'), ['--build'], { stdio: ['ignore', 'ignore', 'inherit'] });
  if (!existsSync(tool)) throw new Error(`caznic-tool was not built (${tool})`);
}

/** Runs caznic-tool with --json; exit code 1 only means "problems found". */
function runTool(command, files) {
  try {
    return JSON.parse(execFileSync(tool, [command, '--json', ...files], { encoding: 'utf8', maxBuffer: 1 << 24 }));
  } catch (e) {
    if (e.status === 1 && e.stdout) return JSON.parse(e.stdout);
    throw e;
  }
}

function schemaValidator(ajv, name) {
  return ajv.compile(JSON.parse(readFileSync(join(root, 'schema', name), 'utf8')));
}

function reportSchema(file, validate) {
  for (const err of validate.errors ?? []) fail(rel(file), `schema: ${err.instancePath || '/'} ${err.message}`);
}

/** The file's content at a git ref, or null if it did not exist there (or git is unavailable). */
function gitShow(ref, file) {
  try {
    return execFileSync('git', ['show', `${ref}:./${rel(file)}`], { cwd: root, encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] });
  } catch {
    return null;
  }
}

function compareVersions(a, b) {
  const pa = semver.exec(a);
  const pb = semver.exec(b);
  for (let k = 1; k <= 3; k++) {
    const d = Number(pa[k]) - Number(pb[k]);
    if (d) return d;
  }
  if (pa[4] === pb[4]) return 0;
  if (!pa[4]) return 1; // a release is above its pre-releases
  if (!pb[4]) return -1;
  return pa[4] < pb[4] ? -1 : 1;
}

function checkDriverRules(file, drv, base) {
  const name = rel(file);
  if (drv.id !== basename(file, '.json')) fail(name, `id "${drv.id}" must equal the file name`);
  if (typeof drv.version !== 'string' || !semver.test(drv.version)) {
    fail(name, `version "${drv.version}" is not a semantic version`);
    return;
  }
  const tests = Array.isArray(drv.tests) ? drv.tests : [];
  if (tests.length === 0) fail(name, 'bundled drivers need test vectors ("tests")');
  const withExpect = tests.some((t) => t.expect && Object.keys(t.expect).length > 0);
  const withWrite = tests.some((t) => Array.isArray(t.write) && t.write.length > 0);
  if (!drv.display && drv.outputs?.length && !withExpect) fail(name, 'needs at least one test vector with a non-empty "expect"');
  if (!drv.display && !drv.outputs?.length && !withWrite) fail(name, 'has no outputs: needs a test vector with a "write" transcript');
  const old = gitShow(base, file);
  if (old === null || old === readFileSync(file, 'utf8')) return;
  let oldVersion = null;
  try {
    oldVersion = JSON.parse(old).version;
  } catch {
    return; // the old file was broken; any valid version is fine
  }
  if (semver.test(oldVersion ?? '') && compareVersions(drv.version, oldVersion) <= 0) {
    fail(name, `changed since ${base} but version ${drv.version} is not above ${oldVersion}`);
  }
}

function checkDrivers(ajv, base) {
  const files = listJson('drivers');
  const validate = schemaValidator(ajv, 'driver-1.schema.json');
  for (const file of files) {
    const drv = readJson(file);
    if (!drv) continue;
    if (!validate(drv)) reportSchema(file, validate);
    checkDriverRules(file, drv, base);
  }
  if (files.length === 0) return 0;
  for (const res of runTool('check-driver', files.map(rel))) {
    for (const p of res.problems) fail(res.file, `${p.path || '/'}${p.col ? `:${p.col}` : ''} ${p.msg}`);
    for (const t of res.tests) if (!t.pass) fail(res.file, `test "${t.name}": ${t.msg}`);
  }
  return files.length;
}

function checkConfigs(ajv) {
  const files = listJson('configs');
  const validate = schemaValidator(ajv, 'config-1.schema.json');
  for (const file of files) {
    const cfg = readJson(file);
    if (cfg && !validate(cfg)) reportSchema(file, validate);
    if (cfg && cfg.id !== basename(file, '.json')) fail(rel(file), `id "${cfg.id}" must equal the file name`);
  }
  if (files.length === 0) return 0;
  for (const res of runTool('check-config', files.map(rel))) {
    for (const p of res.problems) {
      if (p.severity === 'error') fail(res.file, `${p.rule} ${p.path || [p.node, p.port, p.param].filter(Boolean).join('.')} ${p.msg}`);
    }
  }
  return files.length;
}

function main() {
  const at = process.argv.indexOf('--base');
  const base = at > 0 ? process.argv[at + 1] : process.env.CAZNIC_BASE_REF || 'HEAD';
  buildTool();
  process.chdir(root);
  const ajv = new Ajv2020({ allErrors: true, strict: false });
  addFormats(ajv);
  const drivers = checkDrivers(ajv, base);
  const configs = checkConfigs(ajv);
  for (const [file, list] of failures) {
    console.error(`${file}:`);
    for (const msg of list) console.error(`  ${msg}`);
  }
  if (failures.size > 0) {
    console.error(`\n${failures.size} file(s) failed.`);
    process.exit(1);
  }
  console.log(`${drivers} drivers and ${configs} configurations ok.`);
}

main();
