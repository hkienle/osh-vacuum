#!/usr/bin/env node
// run.mjs – The M23 compiler spike (contract §3 A): builds sdk/examples/demo_counter with @yowasp/clang in Node, in
// Playwright WebKit (standing in for WKWebView, macOS) and in Playwright Chromium (standing in for WebView2,
// Windows), then writes sdk/spike/REPORT.md.
//
// Pass: the same bytes everywhere, a cold build within 30 s and a warm one within 5 s, and no need for JSPI or
// cross-origin isolation. The pages are served with the desktop app's CSP (tauri.conf.json) and without COOP/COEP.
//
//   node sdk/spike/run.mjs [--engines node,webkit,chromium]
import { execFileSync, spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { createReadStream, existsSync, readFileSync, readdirSync, statSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { loadavg } from 'node:os';
import { dirname, extname, join, normalize, relative } from 'node:path';
import { fileURLToPath } from 'node:url';
import { readPackageDir } from '../src/package-dir.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const sdk = join(here, '..');
const root = join(sdk, '..');
const example = join(sdk, 'examples/demo_counter');
const yowasp = dirname(fileURLToPath(import.meta.resolve('@yowasp/clang')));
const COLD_MAX_MS = 30000;
const WARM_MAX_MS = 5000;

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.wasm': 'application/wasm',
  '.tar': 'application/x-tar',
};

/** The desktop app's CSP, plus the hash of the page's one inline script (the import map Vite makes unnecessary). */
function pageAndCsp() {
  const importMap = JSON.stringify({ imports: { '@yowasp/clang': '/yowasp/bundle.js' } });
  const conf = JSON.parse(readFileSync(join(root, 'shells/desktop/src-tauri/tauri.conf.json'), 'utf8'));
  const hash = createHash('sha256').update(importMap).digest('base64');
  const csp = conf.app.security.csp.replace("script-src 'self'", `script-src 'self' 'sha256-${hash}'`);
  const html = [
    '<!doctype html>',
    '<meta charset="utf-8">',
    '<title>caznic-driver spike</title>',
    `<script type="importmap">${importMap}</script>`,
    '<script type="module" src="/sdk/spike/page.mjs"></script>',
    '',
  ].join('\n');
  return { html, csp, tauriCsp: conf.app.security.csp };
}

/** Serves the page, sdk/ and the toolchain from localhost (a secure context, like the app's own origin). */
function serve(page) {
  const server = createServer((req, res) => {
    const path = decodeURIComponent(new URL(req.url, 'http://localhost').pathname);
    if (path === '/favicon.ico') {
      res.writeHead(204);
      res.end();
      return;
    }
    if (path === '/') {
      res.writeHead(200, { 'content-type': MIME['.html'], 'content-security-policy': page.csp });
      res.end(page.html);
      return;
    }
    let file = null;
    if (path.startsWith('/sdk/')) file = join(sdk, normalize(path.slice(5)));
    else if (path.startsWith('/yowasp/')) file = join(yowasp, normalize(path.slice(8)));
    const inside = file && (!relative(sdk, file).startsWith('..') || !relative(yowasp, file).startsWith('..'));
    if (!inside || !existsSync(file) || !statSync(file).isFile()) {
      res.writeHead(404);
      res.end();
      return;
    }
    res.writeHead(200, { 'content-type': MIME[extname(file)] ?? 'application/octet-stream', 'content-length': statSync(file).size });
    createReadStream(file).pipe(res);
  });
  return new Promise((resolve) => server.listen(0, '127.0.0.1', () => resolve(server)));
}

/** Samples the resident memory of matching processes every 200 ms; returns a stop function giving the peaks. */
function sampleRss(match) {
  let peakOne = 0;
  let peakAll = 0;
  const tick = () => {
    let out = '';
    try {
      out = execFileSync('ps', ['-axo', 'pid=,rss=,command='], { encoding: 'utf8', maxBuffer: 1 << 24 });
    } catch {
      return;
    }
    let all = 0;
    for (const line of out.split('\n')) {
      const m = /^\s*(\d+)\s+(\d+)\s+(.*)$/.exec(line);
      if (!m || !match(Number(m[1]), m[3])) continue;
      const kb = Number(m[2]);
      all += kb;
      peakOne = Math.max(peakOne, kb);
    }
    peakAll = Math.max(peakAll, all);
  };
  const timer = setInterval(tick, 200);
  tick();
  return () => {
    clearInterval(timer);
    tick();
    return { rssPeakProcessBytes: peakOne * 1024, rssPeakAllBytes: peakAll * 1024 };
  };
}

async function runNode(files) {
  const child = spawn(process.execPath, [join(here, 'node-build.mjs')], { stdio: ['pipe', 'pipe', 'inherit'] });
  const stop = sampleRss((pid) => pid === child.pid);
  let out = '';
  child.stdout.on('data', (d) => (out += d));
  child.stdin.end(JSON.stringify(files));
  const code = await new Promise((resolve) => child.on('close', resolve));
  const rss = stop();
  if (code !== 0) return { ok: false, error: `node exited with ${code}` };
  return { ...JSON.parse(out), ...rss, version: `Node ${process.version}` };
}

/**
 * The browser binary: Playwright's own revision, else the newest other revision of the same browser in the cache
 * (no download; a slightly older build drives fine for this).
 */
function executable(browserType) {
  const wanted = browserType.executablePath();
  if (existsSync(wanted)) return { path: wanted, substituted: false };
  const m = /^(.*\/ms-playwright\/)([a-z_]+)-(\d+)(\/.*)$/.exec(wanted);
  if (!m) return { path: wanted, substituted: false };
  const [, cache, kind, , rest] = m;
  const revisions = readdirSync(cache)
    .map((d) => new RegExp(`^${kind}-(\\d+)$`).exec(d)?.[1])
    .filter((r) => r && existsSync(`${cache}${kind}-${r}${rest}`))
    .map(Number)
    .sort((a, b) => b - a);
  return revisions.length ? { path: `${cache}${kind}-${revisions[0]}${rest}`, substituted: true } : { path: wanted, substituted: false };
}

async function runBrowser(name, url, files) {
  const pw = await import('@playwright/test');
  const browserType = pw[name];
  const exe = executable(browserType);
  const browser = await browserType.launch({ executablePath: exe.path });
  const version = `${name} ${browser.version()}${exe.substituted ? ' (cached build, not the one Playwright pins)' : ''}`;
  const marker = exe.path.split('/ms-playwright/')[1]?.split('/')[0] ?? name;
  const stop = sampleRss((_pid, command) => command.includes(`/ms-playwright/${marker}/`));
  const errors = [];
  try {
    const page = await (await browser.newContext()).newPage();
    page.on('console', (m) => {
      if (m.type() === 'error') errors.push(m.text());
    });
    page.on('pageerror', (e) => errors.push(String(e)));
    await page.goto(url);
    await page.waitForFunction(() => window.spikeReady === true, null, { timeout: 30000 });
    const result = await page.evaluate((f) => window.spikeRun(f), files);
    return { ...result, ...stop(), version, consoleErrors: errors };
  } catch (e) {
    return { ok: false, error: String(e?.message ?? e), ...stop(), version, consoleErrors: errors };
  } finally {
    await browser.close();
  }
}

function mb(bytes) {
  return bytes ? `${(bytes / 1048576).toFixed(0)} MB` : 'n/a';
}

function secs(ms) {
  return ms === undefined ? 'n/a' : `${(ms / 1000).toFixed(2)} s`;
}

function system() {
  const get = (cmd, args) => {
    try {
      return execFileSync(cmd, args, { encoding: 'utf8' }).trim();
    } catch {
      return '?';
    }
  };
  return `macOS ${get('sw_vers', ['-productVersion'])}, ${get('sysctl', ['-n', 'machdep.cpu.brand_string'])}, ${Math.round(
    Number(get('sysctl', ['-n', 'hw.memsize'])) / 2 ** 30,
  )} GB`;
}

function report(results, page, checkedIn) {
  const names = Object.keys(results);
  const ref = results.node?.sha256 ?? results[names[0]]?.sha256;
  const lines = [];
  const verdicts = {};
  for (const name of names) {
    const r = results[name];
    const why = [];
    if (!r.ok) why.push(r.error ? `failed: ${r.error.split('\n')[0]}` : 'the build failed');
    if (r.ok && r.sha256 !== ref) why.push('different bytes than Node');
    if (r.ok && r.sha256 !== r.warmSha256) why.push('cold and warm builds differ');
    if (r.coldMs > COLD_MAX_MS) why.push(`cold build over ${COLD_MAX_MS / 1000} s`);
    if (r.warmMs > WARM_MAX_MS) why.push(`warm build over ${WARM_MAX_MS / 1000} s`);
    verdicts[name] = why;
  }
  const pass = names.every((n) => verdicts[n].length === 0);
  lines.push('# Compiler spike: @yowasp/clang in Node, WebKit and Chromium');
  lines.push('');
  lines.push('Written by `node sdk/spike/run.mjs` (M23 contract §3 A). Do not edit by hand; run it again.');
  lines.push('');
  lines.push(`- Date: ${new Date().toISOString().slice(0, 10)}`);
  lines.push(`- Machine: ${system()}; load average at the start ${loadavg()[0].toFixed(0)} (other builds were running, so times vary)`);
  lines.push(`- Package: \`sdk/examples/demo_counter\`, toolchain \`@yowasp/clang\` ${JSON.parse(readFileSync(join(yowasp, '../package.json'), 'utf8')).version}`);
  lines.push('- Cold: a fresh process or browser context; the first build fetches and compiles the toolchain (about 100 MB) and the SDK runtime. Warm: the second build in the same process or page.');
  lines.push(`- Pages are served from 127.0.0.1 with the desktop app's CSP (\`${page.tauriCsp}\`, plus the hash of the spike's import map) and without COOP/COEP headers.`);
  lines.push('');
  lines.push(`## Verdict: ${pass ? 'PASS' : 'FAIL'}`);
  lines.push('');
  for (const name of names) lines.push(`- ${name}: ${verdicts[name].length ? `FAIL (${verdicts[name].join('; ')})` : 'pass'}`);
  lines.push('');
  if (pass) {
    lines.push('Building inside the desktop app works as planned: `shells/desktop/src/driver-build.ts` loads `@caznic/sdk` and the toolchain lazily, and no Tauri setting has to change (no JSPI, no SharedArrayBuffer, no cross-origin isolation; the CSP already allows `wasm-unsafe-eval` and same-origin fetches).');
  } else {
    lines.push('Recommendation: build on the Node side instead (contract §5 item 7). The desktop shell spawns `sdk/bin/caznic-driver.mjs` as a Tauri sidecar built with Node SEA and returns its result as `DriverBuild`; the webview never loads the toolchain. That is a follow-up milestone, not M23 work.');
  }
  lines.push('');
  lines.push('## Results');
  lines.push('');
  lines.push('| | ' + names.join(' | ') + ' |');
  lines.push('|---|' + names.map(() => '---').join('|') + '|');
  const row = (label, fn) => lines.push(`| ${label} | ${names.map((n) => fn(results[n])).join(' | ')} |`);
  row('Engine', (r) => r.version ?? '?');
  row('Build', (r) => (r.ok ? 'ok' : 'failed'));
  row('Cold build', (r) => secs(r.coldMs));
  row('Warm build', (r) => secs(r.warmMs));
  row('Module', (r) => (r.bytes ? `${r.bytes} B` : 'n/a'));
  row('SHA-256', (r) => (r.sha256 ? `\`${r.sha256.slice(0, 16)}…\`` : 'n/a'));
  row('Same bytes as Node', (r) => (r.sha256 && r.sha256 === ref ? 'yes' : 'no'));
  row('Same bytes as the checked-in module', (r) => (!checkedIn ? 'n/a' : r.sha256 === checkedIn ? 'yes' : 'no'));
  row('Peak JS heap', (r) => mb(r.jsHeapPeakBytes));
  row('Peak wasm memory of one tool run', (r) => mb(r.wasmPeakBytes));
  row('Peak RSS, largest process', (r) => mb(r.rssPeakProcessBytes));
  row('Peak RSS, all processes', (r) => mb(r.rssPeakAllBytes));
  row('crossOriginIsolated', (r) => String(r.crossOriginIsolated));
  row('JSPI in the engine (removed before building)', (r) => String(r.jspi));
  lines.push('');
  lines.push('Notes:');
  lines.push('- Peak JS heap: `process.memoryUsage().heapUsed` in Node and `performance.memory.usedJSHeapSize` in Chromium, sampled between tool runs. WebKit has no such API (n/a); its WebContent process RSS stands in.');
  lines.push('- Peak wasm memory: the largest linear memory of one clang or wasm-ld run (memory never shrinks, so its size after the run is its peak).');
  lines.push('- RSS: sampled every 200 ms with `ps` (Node: the build process; browsers: every process of that Playwright browser).');
  lines.push('- Playwright WebKit is a newer WebKit than the WKWebView of a given macOS; both use JavaScriptCore. WebView2 is Chromium. The manual checks on a real WKWebView and WebView2 stay on the integration list (contract §4 item 10).');
  const failures = names.filter((n) => results[n].error || results[n].consoleErrors?.length || results[n].diagnostics?.length);
  if (failures.length) {
    lines.push('');
    lines.push('## Failures and messages');
    for (const n of failures) {
      const r = results[n];
      lines.push('');
      lines.push(`### ${n}`);
      lines.push('');
      lines.push('```');
      if (r.error) lines.push(r.error);
      for (const e of r.consoleErrors ?? []) lines.push(`console: ${e}`);
      for (const d of r.diagnostics ?? []) lines.push(`${d.file}${d.line ? `:${d.line}` : ''}: ${d.severity}: ${d.msg}`);
      lines.push('```');
    }
  }
  lines.push('');
  return { text: lines.join('\n'), pass };
}

async function main() {
  const at = process.argv.indexOf('--engines');
  const engines = at > 0 ? process.argv[at + 1].split(',') : ['node', 'webkit', 'chromium'];
  const files = readPackageDir(example);
  const page = pageAndCsp();
  const server = await serve(page);
  const url = `http://127.0.0.1:${server.address().port}/`;
  const results = {};
  try {
    for (const name of engines) {
      process.stdout.write(`${name}: building…`);
      results[name] = name === 'node' ? await runNode(files) : await runBrowser(name, url, files);
      const r = results[name];
      console.log(r.ok ? ` cold ${secs(r.coldMs)}, warm ${secs(r.warmMs)}, ${r.sha256?.slice(0, 16)}` : ` failed: ${r.error ?? JSON.stringify(r.diagnostics)}`);
    }
  } finally {
    server.close();
  }
  const wasmFile = join(example, 'demo_counter.wasm');
  const checkedIn = existsSync(wasmFile) ? createHash('sha256').update(readFileSync(wasmFile)).digest('hex') : null;
  const { text, pass } = report(results, page, checkedIn);
  writeFileSync(join(here, 'REPORT.md'), text);
  console.log(`${pass ? 'PASS' : 'FAIL'}: wrote ${relative(process.cwd(), join(here, 'REPORT.md'))}`);
}

await main();
