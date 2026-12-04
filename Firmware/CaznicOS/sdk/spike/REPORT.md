# Compiler spike: @yowasp/clang in Node, WebKit and Chromium

Written by `node sdk/spike/run.mjs` (M23 contract §3 A). Do not edit by hand; run it again.

- Date: 2026-12-04
- Machine: macOS 27.2.1, Apple M1 Pro, 32 GB; load average at the start 24 (other builds were running, so times vary)
- Package: `sdk/examples/demo_counter`, toolchain `@yowasp/clang` 21.1.4-3
- Cold: a fresh process or browser context; the first build fetches and compiles the toolchain (about 100 MB) and the SDK runtime. Warm: the second build in the same process or page.
- Pages are served from 127.0.0.1 with the desktop app's CSP (`default-src 'self'; img-src 'self' data: blob:; style-src 'self' 'unsafe-inline'; font-src 'self' data:; script-src 'self' 'wasm-unsafe-eval'; connect-src 'self' ipc: http://ipc.localhost`, plus the hash of the spike's import map) and without COOP/COEP headers.

## Verdict: PASS

- node: pass
- webkit: pass
- chromium: pass

Building inside the desktop app works as planned: `shells/desktop/src/driver-build.ts` loads `@caznic/sdk` and the toolchain lazily, and no Tauri setting has to change (no JSPI, no SharedArrayBuffer, no cross-origin isolation; the CSP already allows `wasm-unsafe-eval` and same-origin fetches).

## Results

| | node | webkit | chromium |
|---|---|---|---|
| Engine | Node v22.20.0 | webkit 27.2 | chromium 156.0.8078.4 (cached build, not the one Playwright pins) |
| Build | ok | ok | ok |
| Cold build | 2.13 s | 2.81 s | 2.35 s |
| Warm build | 0.04 s | 0.04 s | 0.03 s |
| Module | 11580 B | 11580 B | 11580 B |
| SHA-256 | `8e9054f6bb7d44ce…` | `8e9054f6bb7d44ce…` | `8e9054f6bb7d44ce…` |
| Same bytes as Node | yes | yes | yes |
| Same bytes as the checked-in module | yes | yes | yes |
| Peak JS heap | 24 MB | n/a | 94 MB |
| Peak wasm memory of one tool run | 17 MB | 17 MB | 17 MB |
| Peak RSS, largest process | 765 MB | 821 MB | 1021 MB |
| Peak RSS, all processes | 765 MB | 1056 MB | 1870 MB |
| crossOriginIsolated | null | false | false |
| JSPI in the engine (removed before building) | false | true | true |

Notes:
- Peak JS heap: `process.memoryUsage().heapUsed` in Node and `performance.memory.usedJSHeapSize` in Chromium, sampled between tool runs. WebKit has no such API (n/a); its WebContent process RSS stands in.
- Peak wasm memory: the largest linear memory of one clang or wasm-ld run (memory never shrinks, so its size after the run is its peak).
- RSS: sampled every 200 ms with `ps` (Node: the build process; browsers: every process of that Playwright browser).
- Playwright WebKit is a newer WebKit than the WKWebView of a given macOS; both use JavaScriptCore. WebView2 is Chromium. The manual checks on a real WKWebView and WebView2 stay on the integration list (contract §4 item 10).
