# @caznic/sdk – code blocks for CaznicOS

Code blocks are drivers and logic blocks written in C against `include/caznic_driver.h` (ABI 1) and built to a
small WebAssembly module, which the controller runs in WAMR with a budget per call. This package holds the header,
the runtime that is linked into every module, the build (clang and wasm-ld as WebAssembly, from
[@yowasp/clang](https://yowasp.org/)), the bundle format, the module rules and three examples. The desktop app uses
the same library, so a package gives the same bytes on the command line and in the app.

## A package

```
my_block/
  driver.json      the manifest (schema/package-1.schema.json): ports, params, test vectors, "code": {"abi": 1, …}
  src/my_block.c   the code; more src/*.c and src/*.h are fine, no folders below src
  src/cz_ports.h   generated from driver.json: CZ_IN_*, CZ_OUT_*, CZ_PARAM_* indices; do not edit
  my_block.wasm    the module, written by the build
  LICENSE, README  optional, travel in the bundle
```

`driver.json` needs a `code` block. The build fills in the hash; start with it empty:

```json
"code": { "abi": 1, "wasm_sha256": "" }
```

A package defines `drv_init` and `drv_poll`. `drv_detect`, `drv_write`, `drv_safe` and `drv_stop` are optional.
Plain `int drv_init( void )` is enough; the build exports these names. The functions return `CZ_OK` or a negative
`CZ_ERR_*`. Logic blocks use `"bus": "none"` and `"category": "logic"`. Their test vectors are steps with
`inputs`, `after_ms` and `expect`. Drivers use transcripts per phase (`detect`, `init`, `write`, `poll`, `safe`).
`examples/demo_counter` is a logic block, `examples/demo_servo` an I2C actuator and `examples/pid` a PID
controller (logic).

What a module can use:

- the `cz_*` imports of the header: the block's own bus, ports, parameters, time, log and a small store;
- the SDK runtime: `cz_fmt`, `cz_vfmt`, `cz_logf` (printf-style with exact float formatting), and `cz_alloc` (a bump
  allocator over the rest of memory, never freed);
- `include/libc`:
  - `<string.h>`: memcpy, memset, memmove, memcmp, strlen, strcmp and strncpy.
  - `<math.h>`: single-precision float math from musl, plus sqrt, floor and scalbn.
  - `<stdlib.h>`: abs, labs, llabs and abort, which traps.
  - The compiler's own freestanding headers: stdint, stdbool, stddef, stdarg, float and limits.

There is no malloc, no stdio and no other libc. Memory is two 64 KiB pages: a 16 KiB stack first, then the data,
then the `cz_alloc` arena.

## Building

```sh
node sdk/bin/caznic-driver.mjs build <dir>            # writes src/cz_ports.h and <id>.wasm, sets code.wasm_sha256
node sdk/bin/caznic-driver.mjs build <dir> --check    # builds in memory and compares; writes nothing (CI)
node sdk/bin/caznic-driver.mjs build <dir> --json     # the result as JSON (for caznic-tool driver build)
node sdk/bin/caznic-driver.mjs bundle <dir> -o <id>.czpkg
node sdk/bin/caznic-driver.mjs unbundle <id>.czpkg -o <dir>
```

Exit codes are 0 for ok, 1 for problems and 2 for usage errors. `<dir>` may also be the path of the package's
`driver.json`. Only the hash value is edited in `driver.json`, so the author's layout and comments stay as they are.
The device checks a package with `caznic-tool driver check <dir>`, and `tools/check-drivers.mjs` runs all of it in CI.

From code: `import { buildPackage } from '@caznic/sdk'`. `buildPackage(files)` takes the package's files by
relative path and returns `{ok, manifest, portsHeader, wasm, sha256, diagnostics, log, ms}` (see `index.d.ts`).
The toolchain loads on the first build: about 100 MB of wasm and resources, a few seconds, cached for the session.

### Flags

These flags are fixed by the M23 contract §2.4. Changing them changes every module's bytes and hash.

```
clang --target=wasm32-unknown-unknown -mcpu=mvp -msign-ext -mmutable-globals -mnontrapping-fptoint -O2 -g0
      -ffreestanding -nostdlib -fvisibility=hidden -Werror=date-time -ffile-prefix-map=/pkg=.
      -I /sdk/include -I /sdk/include/libc -I /pkg/src -c <source> -o <object>
wasm-ld --no-entry --stack-first -z stack-size=16384 --initial-memory=131072 --max-memory=131072 --strip-all
        --export-if-defined=cz_abi --export-if-defined=drv_detect --export-if-defined=drv_init
        --export-if-defined=drv_poll --export-if-defined=drv_safe --export-if-defined=drv_stop
        --export-if-defined=drv_write
        <package objects, sorted> <runtime objects, sorted> libclang_rt.builtins.a
```

- The compiler sees the package at `/pkg` and the SDK at `/sdk`. Each source is compiled on its own, because clang
  as WebAssembly cannot spawn a second process.
- The runtime is compiled with the same flags, plus `-I /sdk/runtime/musl/compat` for musl's internal headers.
- Every module is checked against the rules R1–R6 before it is written:
  - no start or data-count section;
  - exactly two pages of its own memory;
  - only `cz` imports, with their exact types;
  - `cz_abi`, `drv_init` and `drv_poll` exported;
  - no bulk-memory, SIMD, reference-type, tail-call or multi-value instructions.

## Development

```sh
npm test -w @caznic/sdk        # ports, bundle, build, module rules, test vectors on a JS reference host
npm run typecheck -w @caznic/sdk
npm run gen -w @caznic/sdk     # after changing include/ or runtime/: regenerates src/sdk-files.mjs
npm run spike -w @caznic/sdk   # the toolchain in Node, WebKit and Chromium (spike/REPORT.md)
```

The build reads the headers and runtime sources from `src/sdk-files.mjs`, a generated copy of `include/` and
`runtime/`, so it needs no file system in a webview. The tests fail when that copy is stale.

## Licences

- **This package** is MIT, like the rest of CaznicOS.
- **compiler-rt builtins.** Every module links `libclang_rt.builtins.a` from LLVM, for helpers such as 64-bit
  division and float conversion. That code becomes part of each module. It is under Apache-2.0 WITH LLVM-exception,
  and the exception means compiled modules carry no attribution requirement.
- **musl.** `runtime/musl/` holds float math from musl v1.2.6 under the MIT licence; see `runtime/musl/COPYRIGHT`.
  The functions linked into a module come under it.
- **@yowasp/clang** (ISC) packages LLVM, clang and lld (Apache-2.0 WITH LLVM-exception) and the WASI resources it
  ships. These are tools, not part of a module. The desktop app bundles them for in-app builds, so their licences
  ship with the desktop app.
