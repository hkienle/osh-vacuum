# WAMR for CaznicOS code blocks

This component holds the WebAssembly runtime of code blocks (proposal §1.4, milestone M23). It runs one engine in
three builds: the ESP32-S3 firmware, the host tests and `caznic-tool`, and the Emscripten simulator.

The engine is WAMR's fast interpreter with instruction metering. `firmware/components/core/vm/drvvm.c` uses it to
implement `vm/drvvm.h`.

## Upstream

| | |
|---|---|
| Project | [WebAssembly Micro Runtime](https://github.com/bytecodealliance/wasm-micro-runtime) |
| Tag | `WAMR-2.4.6` |
| Commit | `0fa421193212b3fb45c7f59ec53662cc2851fcc7` |
| Licence | Apache-2.0 WITH LLVM-exception. `wasm-micro-runtime/LICENSE` is kept as published. |

`vendor.sh` makes `wasm-micro-runtime/`:
1. It shallow-clones the tag.
2. It refuses to continue if the tag points to another commit.
3. It copies the paths listed below and applies `patches/*.patch`.

Run `./vendor.sh --verify` to rebuild that copy in a temporary directory and compare it with the checked-in tree. It
exits 0 when they match.

To update WAMR, change `tag` and `commit` in `vendor.sh`, run it, check that the patches still apply, and run every
test listed under "Tests".

## Vendored paths

Everything is below `wasm-micro-runtime/`, 63 files and 2.2 MB in all. Only the `.c` files named in `CMakeLists.txt`
are compiled.

| Path | Why |
|---|---|
| `LICENSE` | The licence. |
| `core/config.h`, `core/version.h` | Feature defaults and the version that every WAMR file includes. |
| `core/iwasm/include/{wasm_export.h, lib_export.h, wasm_c_api.h}` | The public API (`wasm_export.h`) and the headers it includes. |
| `core/iwasm/common/{wasm_runtime_common, wasm_exec_env, wasm_memory, wasm_native, wasm_loader_common}.{c,h}` | The runtime, execution environments, linear memory, native symbols, shared loader helpers. |
| `core/iwasm/common/{wasm_c_api_internal.h, wasm_shared_memory.h, wasm_suspend_flags.h}` | Headers that the files above include unconditionally. |
| `core/iwasm/common/arch/invokeNative_general.c` | Linked, never called (see `wasm_trap_delete` below). |
| `core/iwasm/interpreter/{wasm.h, wasm_interp.h, wasm_interp_fast.c, wasm_loader.{c,h}, wasm_opcode.h, wasm_runtime.{c,h}}` | The validating loader and the fast interpreter. |
| `core/iwasm/aot/aot_runtime.h`, `core/iwasm/compilation/aot.h` | Included by the common runtime even with AOT off. |
| `core/shared/mem-alloc/` (`ems/`, `mem_alloc.{c,h}`) | WAMR's pool allocator. It is referenced, but CaznicOS uses `Alloc_With_Allocator` instead. |
| `core/shared/platform/include/` | The platform API that `platform/caznic/` implements. |
| `core/shared/utils/bh_*.{c,h}`, `gnuc.h`, `runtime_timer.h` | Utilities: assert, bitmap, string helpers, hash map, LEB128, lists, log, vector. |

## Patches

`patches/0001-metering-writeback.patch` touches four files:
- `wasm_interp_fast.c`: the interpreter counts down a local copy of the instruction limit. The patch writes that copy
  back to the exec env (`SYNC_INSTRUCTION_LIMIT`) at both exits to native code: a normal return, and an exception,
  which includes the limit running out.
- `wasm_runtime_common.{c,h}` and `wasm_export.h` add `wasm_runtime_get_instruction_count_limit(exec_env)`. It returns
  what is left of the limit after a call. drvvm reports `insns = limit - left`.

Without the patch, WAMR 2.4.6 enforces the limit but never says how much was used. The `insns_reported` test checks
the count against a known loop. The patch could be offered upstream.

## Platform layer (`platform/caznic/`)

The same files serve the device, the host and Emscripten.

- `platform_internal.h` defines:
  - the types that WAMR's shared headers name;
  - no-op locks, because only one task runs the VM at a time;
  - a 4 kB page size.

  Under Emscripten it skips WAMR's copy of the WASI types, which would clash with the copy in Emscripten's libc. WASI
  is off, so nothing uses them.
- `caznic_platform.c`:
  - `os_malloc`, `os_realloc`, `os_free`: `memAlloc(MEM_BIG)`, with a size header for realloc.
  - `os_mmap`: a zeroed, 8-aligned `memAlloc(MEM_BIG)` block; `os_mprotect` is a no-op.
  - `os_printf`: collects whole lines and sends them to `logWrite(HAL_LOG_WARN, "wamr: …")`.
  - Time: `halNowUs()`.
  - `os_thread_get_stack_boundary` returns NULL. The fast interpreter does not recurse on wasm calls, and each
    instance's wasm stack has its own limit.
  - `bh_get_tick_ms`: from `runtime_timer.c`, which is not built because it needs threads.
  - `wasm_trap_delete`: a stub for the C-API path of `invokeNative`. Every import is a raw native, so the path is never
    taken.
  - It stops the build with `#error` unless metering, labels-as-values dispatch and the fast interpreter are all on.
- `shared_platform.cmake`: names the platform directory and its source, as WAMR's platforms do.

WAMR's own allocations go through `vm/drvvm.c`'s allocator, set with `Alloc_With_Allocator`. The `os_*` functions only
serve WAMR's fallbacks.

## Build (`CMakeLists.txt`)

- **ESP-IDF:**
  - `idf_component_register` as the component `wamr`;
  - PUBLIC `CAZNIC_HAVE_WAMR=1` and the directory of `wasm_export.h`;
  - compiled with `-std=gnu99`, with warnings visible but never errors.
  - The core has `PRIV_REQUIRES wamr`, so `vm/drvvm.c` replaces `vm/vm_stub.c`.
- **Host:** the static library `caznic_wamr`, with PUBLIC `CAZNIC_HAVE_WAMR=1`.
  - It links `caznic_core` for `memAlloc`, `logWrite` and `halNowUs`, and the core links it back.
  - `sim/run-tests.sh --asan` adds `-fno-sanitize=alignment` for WAMR only: its interpreter frames hold pointers and are
    4-byte aligned on its wasm stack. That is aligned on 32-bit targets, and misaligned but harmless on 64-bit hosts.
- **Emscripten:** the same as the host, plus `BUILD_TARGET_X86_32`. Emscripten has no WAMR target of its own, and
  wasm32 is a 32-bit little-endian machine.

Sources and definitions are listed explicitly. WAMR's `runtime_lib.cmake` is not used, because it adds directory-wide
definitions and, on some hosts, `-m32`.

### Definitions

| Definition | Value | Why |
|---|---|---|
| `WASM_ENABLE_INTERP`, `WASM_ENABLE_FAST_INTERP` | 1 | The fast interpreter is the only engine. |
| `WASM_ENABLE_LABELS_AS_VALUES` | 1 | WAMR checks the instruction limit only in this dispatch. Without it, `for(;;)` never stops (`#error`). |
| `WASM_ENABLE_INSTRUCTION_METERING` | 1 | Per-call instruction budget. |
| `WASM_ENABLE_MINI_LOADER` | 0 | Use the full, validating loader. |
| `WASM_ENABLE_AOT`, `_JIT`, `_LAZY_JIT`, `_FAST_JIT`, `_QUICK_AOT_ENTRY` | 0 | Interpreter only. |
| `WASM_ENABLE_BULK_MEMORY` | 0 | R6: one `memory.fill`/`memory.copy` would do unbounded work for one instruction. The loader refuses them ("unsupported opcode fc 0b"). |
| `WASM_ENABLE_REF_TYPES`, `_SIMD`, `_SIMDE`, `_GC`, `_STRINGREF`, `_TAIL_CALL`, `_EXCE_HANDLING`, `_TAGS`, `_MEMORY64`, `_MULTI_MEMORY`, `_EXTENDED_CONST_EXPR` | 0 | R6: MVP plus sign extension, mutable globals and non-trapping float-to-int only. |
| `WASM_ENABLE_SHARED_MEMORY`, `_THREAD_MGR`, `_LIB_PTHREAD`, `_LIB_WASI_THREADS` | 0 | No threads. |
| `WASM_ENABLE_MULTI_MODULE`, `_LIBC_WASI`, `_LIBC_BUILTIN`, `_LIBC_EMCC`, `_SPEC_TEST`, `_SHARED_HEAP`, `_WASM_CACHE` | 0 | Imports come only from `cz`, bound by drvvm. |
| `WASM_DISABLE_HW_BOUND_CHECK`, `WASM_DISABLE_STACK_HW_BOUND_CHECK`, `WASM_DISABLE_WRITE_GS_BASE` | 1 | Software bounds checks: no signals or guard pages on the device or in the browser. |
| `WASM_CONFIGURABLE_BOUNDS_CHECKS` | 0 | Bounds checks cannot be switched off. |
| `WASM_ENABLE_SHRUNK_MEMORY` | 0 | Keep the linear memory exactly as declared. Otherwise WAMR shrinks it to `__heap_base` when the module exports it. |
| `WASM_CPU_SUPPORTS_UNALIGNED_ADDR_ACCESS` | 0 | The ESP32-S3's code layout everywhere (2-byte aligned, 4-byte handler addresses or offsets). The host and the simulator run the device's interpreter paths, and their PSRAM figures are the device's. |
| `WASM_MEM_ALLOC_WITH_USAGE` | 1 | drvvm's allocator learns which blocks are linear memory, and zeroes them. |
| `WASM_MEM_ALLOC_WITH_USER_DATA`, `WASM_ENABLE_GLOBAL_HEAP_POOL` | 0 | No pool. Every byte goes through drvvm to `memAlloc(MEM_BIG)`, capped at `kVmHeapMax`. |
| `WASM_ENABLE_DEBUG_INTERP`, `_LOAD_CUSTOM_SECTION`, `_CUSTOM_NAME_SECTION`, `_DUMP_CALL_STACK`, `_PERF_PROFILING`, `_MEMORY_PROFILING`, `_MEMORY_TRACING`, `_OPCODE_COUNTER` | 0 | No debugging or profiling. Custom sections are skipped. |
| `WASM_ENABLE_LOG` | 1 | WAMR's error lines reach the device log through `os_printf`. drvvm sets the level to errors. |
| `BH_MALLOC`, `BH_FREE` | `wasm_runtime_malloc`, `wasm_runtime_free` | Utility allocations take the same path. |
| `BH_DEBUG` | 0 | No debug output or asserts. |
| `BUILD_TARGET_X86_32` | Emscripten only | `config.h` needs a target. |

## How drvvm uses WAMR

- **Imports:** the 26 `cz` imports are raw natives (`wasm_runtime_register_natives_raw`). Their signatures use only `i`,
  `I` and `f`, and drvvm validates every pointer itself. Generic `invokeNative` never runs, which matters under
  Emscripten, where it would cast function pointers.
- **Instances:**
  - `wasm_runtime_instantiate_ex` with `max_memory_pages = 2` and app heap 0. `cz_alloc` takes its arena from linear
    memory.
  - **Wasm stack: 16 kB per instance** (`kWasmStack` in drvvm.c). It holds the interpreter frames and operand cells,
    not the C stack, which lives in linear memory (`-z stack-size=16384`).
  - Endless recursion ends with a trap ("wasm operand stack overflow"), tested by `stack_overflow_traps`.
- **Loading:** `wasm_binary_freeable = true`, so drvvm frees its copy of the module bytes right after loading.
- **R7:** `cz_abi()` runs once at load, with a 10,000-instruction limit, on a temporary instance without a host. Any
  import called there traps.
- **Extra rejection:** an export named `__post_instantiate`. WAMR would run it at every instantiation outside every
  budget, as it would a start function.
- **What one instruction is:** the budget and `insns` count fast-interpreter dispatches. `local.get` and constants fold
  into operands, and `local.set` fuses with the operation before it. The counted loop in `sim/tests/vm/t_vm.wat` costs
  exactly 6 per iteration (compare, `br_if`, `mul`, `add`, `add`, `br`).

## Measurements (2026-12-04)

The measurements ran on an M1 Pro MacBook with Node 22.20, Emscripten 7.0.1 and ESP-IDF 6.0.1.

### Flash

| Build | Image | Against 968,544 B |
|---|---|---|
| `firmware/build.sh` as is | 968,437 B | −107 B |
| VM linked in (measurement build) | 1,061,657 B | **+93,113 B** |

- **As is:** nothing calls the VM before package C wires it in, so the linker drops drvvm and WAMR.
- **Measurement build:** the ten `vm*` entry points were kept with `-Wl,-u` in a separate build directory.
  - `libwamr.a`: 73,135 B (71,876 B code).
  - The rest is drvvm and the libc functions it pulls in.
  - Internal RAM: `.bss` +1,424 B, `.data` +1,456 B.
  - Gate: ≤ 1.40 MB. It passes.

### Simulator (`caznic-sim.wasm`, Release)

| Build | `caznic-sim.wasm` |
|---|---|
| Unchanged until the VM is called | 491,176 B |
| VM linked in (measurement build) | 631,893 B (**+140,717 B**) |

### PSRAM

Figures are from `vmHeapUsed()`. "wasm32" is the Emscripten build (32-bit, like the device). "Host" is 64-bit.

| | wasm32 | host |
|---|---|---|
| Runtime after `vmInit` | 39 B | 55 B |
| One instance of a maximal module (128 KiB linear memory, 16 KiB wasm stack, instance structures) | 151,202 B | 153,026 B |
| One instance of `t_vm.wasm` | 148,825 B | 149,489 B |
| `t_vm.wasm` (911 B) loaded | 4,862 B | 6,382 B |
| Typical maximal module (194,991 B, compiled-C-like code), loaded | 501,892 B | 507,976 B |
| Dense maximal module (194,991 B of `i32.eqz`, 8 B each re-encoded), loaded | 1,566,074 B | 1,571,766 B |
| Extra while a typical maximal module loads (R7 instance, loader scratch) | | +196,666 B (peak 704,642 B) |
| 4 typical maximal modules + 7 instances | 3,066,021 B | 3,103,141 B |

Against `kVmHeapMax = 3 MiB` (3,145,728 B):
- 4 typical maximal modules loaded first, then 7 instances, fit with 80 kB (wasm32) or 43 kB (host) to spare.
- 3 such modules and 7 instances, then the 4th module, do not fit: the load needs the extra ~197 kB.
- The contract's own maximum, 5 modules and 7 instances, needs about 3.6 MB.

The change request is in the M23-B report.

### Speed

| Where | Dispatches per second | `for(;;)` stopped at 2 M |
|---|---|---|
| Native, Release (`-O3`) | ~740 M | 4.4 ms |
| Native, Debug (`sim/run-tests.sh`) | ~176 M | |
| Node 22, Emscripten Release (`sim/wasm/test-vm.sh`) | 465 M | 4.4 ms |
| Spike, before the final configuration (unaligned layout): native Release | 812 M | 4.7 ms |
| Spike: Node | 257 M | 6.3 ms |

The contract requires at least 20 M/s under Node. `test-vm.sh` checks this on every run.

## Tests

- **`sim/run-tests.sh` and `sim/run-tests.sh --asan`:** include `test_vm` (`sim/tests/test_vm.c`). Its test modules
  are `sim/tests/vm/*.wat`. `sim/tests/vm/build.sh` converts them into the checked-in `.wasm` with wabt 1.0.39 through
  npx. Neither CMake nor ctest runs Node.
- **`sim/wasm/test-vm.sh`:** builds `test_vm` with Emscripten for Node (`CAZNIC_EM_TESTS`) and runs it.
- **`vendor.sh --verify`:** the vendored tree matches the tag plus the patches.
