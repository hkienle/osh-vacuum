# M23 contract: the custom-block runtime

The design contract the M23 work packages were built against (2026-12-04), kept because the code cites its sections
("M23 contract §2.5"). It is a record, not the documentation: DRIVERS.md "Code", PROTOCOL.md, MCP.md and PLAN.md
§5.10 describe what was built. Where this text and the build differ, the build and those documents are right:

- Time spent waiting for a bus lock is not charged to a call (§2.5, as planned); the lock stays taken across the
  hold check and the transfer, so a send is either refused or goes out before the safe bytes.
- `cz_delay_us` sleeps its whole milliseconds and busy-waits the rest; it never ends early.
- `cz_param_text` reads text parameters only; on an enum it traps (`cz_param` gives the index).
- `drv.check` gives a SHA-256 mismatch or a module the VM refuses as an `invalid_driver` error, not as `ok: false`.
- A `drv.test` of a code package spaces its polls by `period_ms`, at most 500 ms. Each consuming command has its own
  upload cap, and `drv.check`, `drv.test` and `drv.install` free a module upload in every case.
- Stores also cap at 32 keys. `kVmHeapMax` is 4 MiB. The loader also refuses an export `__post_instantiate` and an
  unknown or out-of-order section.
- The logic steps of all test vectors together run `drv_poll` at most 1000 times.
- `drivers_build` and the guide's `code` section landed in M23, not M24.

## 0. Facts checked, and how

| Fact | How it was checked |
|---|---|
| WAMR tag `WAMR-2.4.6` = commit `0fa421193212b3fb45c7f59ec53662cc2851fcc7` (lightweight tag, 2026-11-17) | `git ls-remote https://github.com/bytecodealliance/wasm-micro-runtime 'refs/tags/WAMR-2.4.6*'`. The repo now redirects to the `wasm-micro-runtime` org (GitHub API 301); I used `api.github.com/repositories/184654298`. |
| `wasm_runtime_set_instruction_count_limit` | Present in 2.4.0 and 2.4.6, absent in 2.3.0 and 2.2.0. Checked by reading `core/iwasm/include/wasm_export.h` at each tag (raw.githubusercontent). |
| Fast-interpreter metering | The check sits only in `FETCH_OPCODE_AND_DISPATCH` (labels-as-values). The remaining count is the local `instructions_left` and is never written back to `exec_env`. Checked by reading `core/iwasm/interpreter/wasm_interp_fast.c` at the tag. |
| ESP registry `espressif/wasm-micro-runtime` | Latest is 2.4.0~1 (Aug 2025). No metering option in its CMake/Kconfig. It needs pthread, lwip and esp_timer. Checked via the components.espressif.com API. Not used. |
| `@yowasp/clang` | Versions 21.1.4-1, 21.1.4-3, 22.0.0-git…-13; about 104 MB unpacked. Pin **21.1.4-3**, integrity `sha512-xeAA7iFvDZ/C32d/h/BDSpmxEZePnorpi+EfaORDWwJN3c9rFXHvUVoHb+alo8U8jNaxJMWBLLGecT55D/YQKA==`. Checked with `npm view @yowasp/clang@21.1.4-3 version dist.integrity`. |
| `wabt@1.0.39` | Has the bin `wat2wasm`. Checked with `npm view wabt@1.0.39 bin`. |
| musl `v1.2.6` | Ref `9fa28ece75d8a2191de7c5bb53bed224c5947417`. Checked with `git ls-remote https://git.musl-libc.org/git/musl`. |
| Toolchain | ESP-IDF 6.0.1 (`dependencies.lock`). |
| Current image | `firmware/build/caznicos.bin` is 968,544 B. The 4 MB layout has a 0x180000 (1,572,864 B) app slot and 896 kB of storage. |
| Local tools | node v22.20.0; emcc 7.0.1-git; Apple clang 21 (wasm32 target but **no wasm-ld**, so yowasp is needed even locally); no wat2wasm / wasm-tools. |
| Playwright | Browsers in `~/Library/Caches/ms-playwright` (chromium-1248, webkit-2388); `@playwright/test ^1.65.2` in `shells/web`. |

## 1. Phase 0: scaffold by the orchestrator, before the agents start

1. Confirm M22 is committed (`ae4479f`) and the tree is clean.

2. Create or change exactly these files. Every one of them builds as it stands.

   | File | Content | Owner afterwards |
   |---|---|---|
   | `firmware/components/core/vm/drvvm.h` | Verbatim from §2.1 | frozen |
   | `firmware/components/core/vm/vm_common.c` | Verbatim from §2.2 | frozen |
   | `firmware/components/core/vm/vm_stub.c` | Verbatim from §2.2 | frozen |
   | `sdk/include/caznic_driver.h` | Verbatim from §2.3 | frozen |
   | `firmware/components/wamr/CMakeLists.txt` | Placeholder: `if(ESP_PLATFORM)` → `idf_component_register()` → `endif()`. Nothing on the host. | B |
   | `firmware/components/core/CMakeLists.txt` | See the bullets below this table | C |
   | `sim/CMakeLists.txt` | See the bullets below this table | B |
   | `sim/tests/check_layers.cmake` | `set(rank_vm 2)`; add `vm` to the `foreach(layer …)` list | frozen |
   | `firmware/components/core/base/err.h` / `err.c` | Append `ERR_TRAP` (name `"trap"`) and `ERR_PENDING` (name `"internal"`; never on the wire) before `ERR_COUNT` | C |
   | `app/src/platform.ts` | The §2.13 types and the optional `buildDriver` member | frozen |
   | `package.json` (root) | Add `"sdk"` to `workspaces` | A |
   | `sdk/package.json` | `{"name":"@caznic/sdk","version":"0.1.0","private":true,"type":"module","license":"MIT"}`, then run `npm install` to refresh `package-lock.json` | A |

   **`firmware/components/core/CMakeLists.txt` changes:**
   - Add `"${CMAKE_CURRENT_LIST_DIR}/vm/*.c"` to the glob.
   - Append `"${CMAKE_CURRENT_LIST_DIR}/../../../sdk/include"` to `CAZNIC_CORE_INCLUDES`. Never add `sdk/include/libc`.
   - ESP: add `PRIV_REQUIRES wamr` to `idf_component_register`.
   - Host: after `add_library(caznic_core …)`, add `if(TARGET caznic_wamr)` → `target_link_libraries(caznic_core PRIVATE caznic_wamr)` → `endif()`.

   **`sim/CMakeLists.txt` changes:**
   - Before `add_subdirectory(core)`: `add_subdirectory("${CAZNIC_ROOT}/firmware/components/wamr" wamr)`.
   - Directly after it:
     - `include("${CAZNIC_ROOT}/firmware/components/core/driver/native_packages.cmake" OPTIONAL RESULT_VARIABLE CAZNIC_NATIVE_CMAKE)`
     - then `if(CAZNIC_NATIVE_CMAKE)` → `caznic_native_packages(caznic_core)` → `endif()`.
   - Add `target_compile_definitions(caznic-tool PRIVATE CAZNIC_ROOT="${CAZNIC_ROOT}")`.

3. Verify the scaffold with `sim/run-tests.sh`, `cd firmware && ./build.sh` and `npm run typecheck`. Commit it as "CaznicOS: M23 scaffold".

4. From the git root, for each x in a, b, c, d:
   - `git worktree add ../osh-vacuum-m23-<x> -b m23-<x>`
   - Agent x works in `../osh-vacuum-m23-<x>/Firmware/CaznicOS` and runs `npm ci` there first.

**Ownership rules:**
- Every file has exactly one owner (§3).
- A frozen file changes only through the orchestrator. If an agent needs a change, it stops that part and reports it.
- Only A changes `package-lock.json` and `.gitignore`. Nobody else adds npm dependencies.
- Off-limits for all four agents: `docs/**`, `README.md`, `app/src/assets/catalog.json`, `schema/driver-1.schema.json`, the existing `drivers/*.json`.
- Tests that need another package's work use the gate in §2.12. They are never deleted or weakened.

## 2. Pinned interfaces

### 2.1 `firmware/components/core/vm/drvvm.h` (verbatim)

```c
// drvvm.h – The code-block VM (proposal §1.4, M23): WAMR 2.4.6 fast interpreter with instruction metering. Checks and
// loads wasm modules, runs instances with their own 128 kB linear memory in PSRAM, binds the "cz" imports of
// caznic_driver.h to host callbacks and enforces the per-call budgets. Implemented by vm/drvvm.c with
// firmware/components/wamr (CAZNIC_HAVE_WAMR defined), else by vm/vm_stub.c. Frozen by the M23 contract.
//
// Threading: vmAvailable, vmFnName, vmStatusName and g_vmBudget may be used from any task. Every other function runs
// on one task at a time: the drvvm task on the device; the calling thread in the simulator, tests and caznic-tool.
// vmInit and vmShutdown run while no other vm function runs.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kVmAbi          = 1,                // cz_abi() must return it
  kVmMaxModules   = 5,                // 4 packages of the running graph + 1 for drv.check / drv.test
  kVmMaxInstances = 7,                // 6 code nodes + 1 for drv.check / drv.test
  kVmWasmMax      = 196608,           // bytes of one module
  kVmMemPages     = 2,                // linear memory: exactly 2 x 64 kB (min = max), defined, not imported
  kVmHeapMax      = 3 * 1024 * 1024,  // PSRAM for all modules and instances together
  kVmMsgMax       = 80,               // vm_result_t.msg incl. terminator
  kVmStrMax       = 256,              // bytes the VM reads of a string argument (log, out_text, store key)
};

typedef enum { VM_FN_DETECT = 0, VM_FN_INIT, VM_FN_POLL, VM_FN_WRITE, VM_FN_STOP, VM_FN_SAFE, VM_FN_COUNT } vm_fn_t;

// Budget of one call: instructions (fast-interpreter dispatches) and time spent inside imports, bus-lock waits
// excluded. Running out of either ends the call (VM_BUDGET_INSNS, VM_BUDGET_TIME).
typedef struct {
  uint32_t insns;
  uint32_t hostMs;
} vm_budget_t;

extern const vm_budget_t g_vmBudget[VM_FN_COUNT];  // detect 2M/150, init 20M/2000, poll and write 2M/150, stop and safe 0.5M/100

const char * vmFnName( vm_fn_t t_fn );  // "drv_detect", "drv_init", "drv_poll", "drv_write", "drv_stop", "drv_safe"

typedef enum {
  VM_OK = 0,        // the function returned; ret holds its i32 result (0 for drv_stop)
  VM_MISSING,       // the module does not export the function (only optional ones can be missing)
  VM_TRAP,          // a wasm trap, or an import that trapped (bad pointer, bad port, unterminated text)
  VM_BUDGET_INSNS,  // instruction budget used up
  VM_BUDGET_TIME,   // import-time budget used up
  VM_DEAD,          // an earlier call of this instance trapped or ran out of budget: free it and make a new one
  VM_NO_MEMORY,     // kVmHeapMax, kVmMaxModules or kVmMaxInstances reached, or an allocation failed
  VM_INVALID,       // vmModuleLoad refused the module
  VM_UNAVAILABLE,   // this build has no VM
  VM_STATUS_COUNT
} vm_status_t;

const char * vmStatusName( vm_status_t t_s );  // "ok" "missing" "trap" "budget" "budget" "dead" "no_memory" "invalid" "unavailable"

typedef struct {
  vm_status_t status;
  int32_t     ret;             // VM_OK: the i32 result
  uint32_t    insns;           // instructions this call executed
  uint32_t    hostUs;          // time this call spent in imports, bus-lock waits excluded
  char        msg[kVmMsgMax];  // why, for every status except VM_OK and VM_MISSING ("" for those)
} vm_result_t;

// ---------------------------------------------------------------- host callbacks

typedef enum {
  VM_IO_I2C_WRITE = 0,   // w, wn
  VM_IO_I2C_READ,        // r, rn
  VM_IO_I2C_WRITE_READ,  // w, wn, repeated START, r, rn (rn 0: a plain write)
  VM_IO_I2C_AUX,         // addr; w, wn and/or r, rn
  VM_IO_SPI,             // w = tx or NULL (zeros go out), r = rx or NULL (dropped), wn = rn = n; flags
  VM_IO_UART_WRITE,      // w, wn
  VM_IO_UART_READ,       // r, rn = max, timeoutMs; result: bytes received (0 after a timeout)
  VM_IO_UART_AVAILABLE,  // result: bytes waiting
} vm_io_kind_t;

// One bus request of an import. w and r point into the instance's linear memory and are valid during the callback
// only. The VM returns CZ_ERR_ARGS for a length above CZ_XFER_MAX without calling the host; everything else (zero
// lengths, NULL combinations, addresses, timeouts) is the host's to judge.
typedef struct {
  uint8_t         kind;       // vm_io_kind_t
  uint8_t         addr;       // VM_IO_I2C_AUX: as passed
  uint32_t        flags;      // VM_IO_SPI: CZ_SPI_KEEP_CS
  uint32_t        timeoutMs;  // VM_IO_UART_READ: as passed
  const uint8_t * w;
  uint32_t        wn;
  uint8_t *       r;
  uint32_t        rn;
  uint32_t        waitUs;     // set by the host: time spent waiting for a bus lock (not charged)
} vm_io_t;

typedef struct {
  bool     valid;  // the linked value is valid this tick (an unlinked input: true)
  float    num;    // what cz_in returns (bool 0/1, color as a float)
  uint32_t bits;   // what cz_in_bool (non-zero = true) and cz_in_color (0xRRGGBB) return
} vm_in_t;

typedef enum { VM_OUT_NUM = 0, VM_OUT_BOOL, VM_OUT_COLOR, VM_OUT_TEXT, VM_OUT_INVALID } vm_out_kind_t;

typedef struct {
  uint8_t      kind;  // vm_out_kind_t: cz_out, cz_out_bool, cz_out_color, cz_out_text, cz_out_invalid
  float        num;
  uint32_t     bits;  // bool 0/1, color 0xRRGGBB
  const char * text;  // VM_OUT_TEXT: terminated; the host cuts it to the port's size
} vm_out_t;

#define VM_HOST_TRAP INT32_MIN  // a callback returns this to end the call with VM_TRAP ("cz_<import>: …")

typedef struct {
  // Bus imports: CZ_OK, a count >= 0 (UART read, available), a CZ_ERR_* code, or VM_HOST_TRAP.
  int32_t ( *io )( void * t_ctx, vm_io_t * t_io );
  // cz_in*: fills *t_v; 0, or VM_HOST_TRAP for an index out of range.
  int32_t ( *in )( void * t_ctx, uint32_t t_port, vm_in_t * t_v );
  // cz_out*: 0, or VM_HOST_TRAP for an index out of range or a kind that does not fit the port.
  int32_t ( *out )( void * t_ctx, uint32_t t_port, const vm_out_t * t_v );
  // cz_param (t_text NULL): sets *t_num, returns 0. cz_param_text: copies the text cut to t_cap - 1 bytes and
  // terminated, returns its full length. VM_HOST_TRAP for an index out of range or a parameter of the wrong type.
  int32_t ( *param )( void * t_ctx, uint32_t t_index, float * t_num, char * t_text, uint32_t t_cap );
  bool ( *armed )( void * t_ctx );
  void ( *log )( void * t_ctx, const char * t_line );  // terminated; the host cuts, sanitises and rate-limits
  // Store: get returns the value's full length (copies at most t_cap bytes), CZ_ERR_NOT_FOUND or CZ_ERR_ARGS;
  // set returns CZ_OK, CZ_ERR_NOSPACE or CZ_ERR_ARGS. Keys are terminated, as passed (the host validates them).
  int32_t ( *storeGet )( void * t_ctx, const char * t_key, uint8_t * t_buf, uint32_t t_cap );
  int32_t ( *storeSet )( void * t_ctx, const char * t_key, const uint8_t * t_buf, uint32_t t_len );
  uint64_t ( *nowUs )( void * t_ctx );            // cz_micros, cz_millis and the import-time budget
  void ( *delayUs )( void * t_ctx, uint32_t t_us );  // cz_delay_us as passed (the host clamps it)
} vm_host_t;

// ---------------------------------------------------------------- runtime

bool   vmAvailable( void );  // false without WAMR and after vmInit failed
err_t  vmInit( void );       // ERR_OK (also without WAMR) or ERR_NO_MEMORY; idempotent
void   vmShutdown( void );   // frees every instance and module
size_t vmHeapUsed( void );   // PSRAM bytes the VM holds now

typedef struct vm_module vm_module_t;
typedef struct vm_inst   vm_inst_t;

// Checks (M23 contract §2.4) and loads a module; the bytes are copied. NULL on failure: t_res->status VM_INVALID
// (msg names the rule), VM_NO_MEMORY or VM_UNAVAILABLE.
vm_module_t * vmModuleLoad( const uint8_t * t_bytes, size_t t_len, vm_result_t * t_res );

// Frees a module; its instances are freed first by the caller. NULL is ignored.
void vmModuleFree( vm_module_t * t_m );

// Whether the module exports t_fn (always true for drv_init and drv_poll).
bool vmModuleHas( const vm_module_t * t_m, vm_fn_t t_fn );

// A new instance with fresh linear memory; nothing runs yet. t_host and t_ctx stay valid until vmInstFree.
// NULL on failure (t_res: VM_NO_MEMORY, VM_UNAVAILABLE).
vm_inst_t * vmInstNew( vm_module_t * t_m, const vm_host_t * t_host, void * t_ctx, vm_result_t * t_res );

void vmInstFree( vm_inst_t * t_i );  // NULL is ignored

// Calls an exported function with the budget g_vmBudget[t_fn]; fills *t_res and returns t_res->status. After VM_TRAP
// or VM_BUDGET_* the instance is dead: every later call returns VM_DEAD.
vm_status_t vmCall( vm_inst_t * t_i, vm_fn_t t_fn, vm_result_t * t_res );
```

### 2.2 `vm/vm_common.c` and `vm/vm_stub.c` (verbatim)

```c
// vm_common.c – The budgets and names of drvvm.h, shared by vm/drvvm.c and vm/vm_stub.c (M23 contract; frozen).
#include "vm/drvvm.h"

const vm_budget_t g_vmBudget[VM_FN_COUNT] = {
  [VM_FN_DETECT] = { 2000000u, 150u }, [VM_FN_INIT] = { 20000000u, 2000u }, [VM_FN_POLL] = { 2000000u, 150u },
  [VM_FN_WRITE]  = { 2000000u, 150u }, [VM_FN_STOP] = { 500000u, 100u },    [VM_FN_SAFE] = { 500000u, 100u },
};

const char * vmFnName( vm_fn_t t_fn ) {

  static const char * const kNames[VM_FN_COUNT] = { "drv_detect", "drv_init", "drv_poll", "drv_write", "drv_stop", "drv_safe" };
  return (unsigned)t_fn < (unsigned)VM_FN_COUNT ? kNames[t_fn] : "?";
}

const char * vmStatusName( vm_status_t t_s ) {

  static const char * const kNames[VM_STATUS_COUNT] = { "ok", "missing", "trap", "budget", "budget", "dead", "no_memory", "invalid", "unavailable" };
  return (unsigned)t_s < (unsigned)VM_STATUS_COUNT ? kNames[t_s] : "?";
}
```

```c
// vm_stub.c – drvvm.h for builds without WAMR (CAZNIC_HAVE_WAMR undefined): no code VM; hello.caps lacks "code".
#include "vm/drvvm.h"

#ifndef CAZNIC_HAVE_WAMR

#include <stdio.h>
#include <string.h>

static void unavailable( vm_result_t * t_res ) {

  if ( t_res ) {

    memset( t_res, 0, sizeof *t_res );
    t_res->status = VM_UNAVAILABLE;
    snprintf( t_res->msg, sizeof t_res->msg, "this build has no code VM" );
  }
}

bool   vmAvailable( void ) { return false; }
err_t  vmInit( void ) { return ERR_OK; }
void   vmShutdown( void ) {}
size_t vmHeapUsed( void ) { return 0; }

vm_module_t * vmModuleLoad( const uint8_t * t_bytes, size_t t_len, vm_result_t * t_res ) {

  (void)t_bytes;
  (void)t_len;
  unavailable( t_res );
  return NULL;
}

void vmModuleFree( vm_module_t * t_m ) { (void)t_m; }

bool vmModuleHas( const vm_module_t * t_m, vm_fn_t t_fn ) {

  (void)t_m;
  (void)t_fn;
  return false;
}

vm_inst_t * vmInstNew( vm_module_t * t_m, const vm_host_t * t_host, void * t_ctx, vm_result_t * t_res ) {

  (void)t_m;
  (void)t_host;
  (void)t_ctx;
  unavailable( t_res );
  return NULL;
}

void vmInstFree( vm_inst_t * t_i ) { (void)t_i; }

vm_status_t vmCall( vm_inst_t * t_i, vm_fn_t t_fn, vm_result_t * t_res ) {

  (void)t_i;
  (void)t_fn;
  unavailable( t_res );
  return VM_UNAVAILABLE;
}

#endif
```

B's `vm/drvvm.c`, and any other B file in `vm/`, is wrapped in `#ifdef CAZNIC_HAVE_WAMR … #endif`. B's wamr target defines that macro as a PUBLIC/INTERFACE compile definition.

### 2.3 `sdk/include/caznic_driver.h` (verbatim)

```c
// caznic_driver.h – The API of CaznicOS code blocks (proposal §1.3), ABI 1. A package's sources include this header and
// the generated "cz_ports.h". The same sources build to wasm32 (installed blocks, run by WAMR) and natively (bundled,
// reviewed blocks). Frozen by the M23 contract; any change needs a new ABI number.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CZ_ABI 1

// Results of imports and of the drv_* functions: 0 (or a count) on success, a negative code on failure.
#define CZ_OK               0
#define CZ_ERR_NACK        -1   // the device did not acknowledge
#define CZ_ERR_BUS         -2   // bus error
#define CZ_ERR_TIMEOUT     -3   // no answer in time
#define CZ_ERR_REFUSED     -4   // sending is blocked while the actuator is held (§2.5), or not the block's address
#define CZ_ERR_ARGS        -5   // a length of 0 or above CZ_XFER_MAX, a bad key, a bad combination
#define CZ_ERR_CHECK       -6   // drv_*: the device is not the expected one
#define CZ_ERR_RANGE       -7   // drv_*: a value out of range
#define CZ_ERR_UNSUPPORTED -8   // an import of another bus than the block's
#define CZ_ERR_NOSPACE     -9   // the store is full
#define CZ_ERR_NOT_FOUND  -10   // no such store key

#define CZ_XFER_MAX            256    // bytes per transfer and direction
#define CZ_DELAY_MAX_US        20000  // cz_delay_us waits at most this long per call
#define CZ_UART_TIMEOUT_MAX_MS 100    // cz_uart_read waits at most this long
#define CZ_TEXT_MAX            32     // text values incl. terminator
#define CZ_LOG_MAX             96     // a cz_log line incl. terminator; longer lines are cut
#define CZ_KEY_MAX             15     // store keys: 1-15 of [a-z0-9_]
#define CZ_STORE_MAX           1024   // bytes of all stored values of one package

#define CZ_SPI_KEEP_CS 1u  // leave chip select low; it rises at the next transfer without the flag, at the latest when the drv_* function returns

#if defined( __wasm__ )
#define CZ_IMPORT( name ) __attribute__( ( import_module( "cz" ), import_name( #name ) ) )
#else
#define CZ_IMPORT( name )
#endif

// ---------------------------------------------------------------- bus: only the block's own device (I2C: its address,
// plus the manifest's i2c.aux addresses for cz_i2c_aux; SPI: its chip select; UART: the J40 UART)
CZ_IMPORT( i2c_write ) int cz_i2c_write( const uint8_t * d, size_t n );
CZ_IMPORT( i2c_read ) int cz_i2c_read( uint8_t * d, size_t n );
CZ_IMPORT( i2c_write_read ) int cz_i2c_write_read( const uint8_t * w, size_t wn, uint8_t * r, size_t rn );
CZ_IMPORT( i2c_aux ) int cz_i2c_aux( uint8_t addr, const uint8_t * w, size_t wn, uint8_t * r, size_t rn );
CZ_IMPORT( spi_transfer ) int cz_spi_transfer( const uint8_t * tx, uint8_t * rx, size_t n, uint32_t flags );
CZ_IMPORT( uart_write ) int cz_uart_write( const uint8_t * d, size_t n );
CZ_IMPORT( uart_read ) int cz_uart_read( uint8_t * d, size_t max, uint32_t timeout_ms );  // bytes received, 0 after a timeout
CZ_IMPORT( uart_available ) int cz_uart_available( void );

// ---------------------------------------------------------------- ports and parameters (indices from cz_ports.h)
CZ_IMPORT( in ) float cz_in( int p );
CZ_IMPORT( in_bool ) bool cz_in_bool( int p );
CZ_IMPORT( in_color ) uint32_t cz_in_color( int p );
CZ_IMPORT( in_valid ) bool cz_in_valid( int p );
CZ_IMPORT( out ) void cz_out( int p, float v );  // NaN or infinity: the output becomes invalid
CZ_IMPORT( out_bool ) void cz_out_bool( int p, bool b );
CZ_IMPORT( out_color ) void cz_out_color( int p, uint32_t c );
CZ_IMPORT( out_text ) void cz_out_text( int p, const char * s );  // cut to CZ_TEXT_MAX - 1 bytes
CZ_IMPORT( out_invalid ) void cz_out_invalid( int p );
CZ_IMPORT( param ) float cz_param( int i );  // num, bool 0/1, color, enum: its numeric value or option index
CZ_IMPORT( param_text ) int cz_param_text( int i, char * buf, size_t n );  // text and enum params; returns the full length

// ---------------------------------------------------------------- time and the rest
CZ_IMPORT( micros ) uint64_t cz_micros( void );
CZ_IMPORT( millis ) uint32_t cz_millis( void );
CZ_IMPORT( delay_us ) void cz_delay_us( uint32_t us );
CZ_IMPORT( armed ) bool cz_armed( void );  // false while the block's sends are blocked (§2.5)
CZ_IMPORT( log ) void cz_log( const char * msg );  // rate-limited
CZ_IMPORT( store_get ) int cz_store_get( const char * key, void * buf, size_t n );  // the value's length; copies at most n bytes
CZ_IMPORT( store_set ) int cz_store_set( const char * key, const void * buf, size_t n );

// ---------------------------------------------------------------- what the package defines
// drv_init and drv_poll are required, the rest optional. They return CZ_OK or a negative CZ_ERR_* code (any other
// negative value counts as CZ_ERR_CHECK). The host never runs two of one instance at a time.
int  drv_detect( void );  // is this the expected device? Runs before drv_init (not run by i2c_scan)
int  drv_init( void );
int  drv_poll( void );    // every period_ms
int  drv_write( void );   // inputs or live parameters changed (at most every write.min_ms)
void drv_stop( void );    // the node leaves the graph
int  drv_safe( void );    // actuators: after the host sent the safe bytes; it may send while it runs

// ---------------------------------------------------------------- SDK runtime (sdk/runtime; not imports)
int    cz_fmt( char * buf, size_t n, const char * fmt, ... ) __attribute__( ( format( printf, 3, 4 ) ) );
int    cz_vfmt( char * buf, size_t n, const char * fmt, va_list ap );
void   cz_logf( const char * fmt, ... ) __attribute__( ( format( printf, 1, 2 ) ) );
void * cz_alloc( size_t n );  // 8-byte aligned, from a fixed arena, never freed; NULL when it is used up

#ifdef __cplusplus
}
#endif
```

**`cz_fmt` subset:**
- Conversions `%d %i %u %x %X %c %s %f %e %g %%`.
- Flags `- 0 + space`, width, `.precision`, length `l ll z`.
- Returns the full length, like `snprintf`.

**What follows from the header:**
- Exports come from the link flags (§2.4), not from attributes.
- `cz_abi` is defined by the SDK runtime in wasm builds only.

### 2.4 The wasm module (B enforces it at load, A's build and self-check produce it)

**Imports.** Module `"cz"`. Wasm types use `i` = i32, `I` = i64, `f` = f32.

| Import | Type | Import | Type |
|---|---|---|---|
| `i2c_write` | (i i)→i | `out` | (i f)→() |
| `i2c_read` | (i i)→i | `out_bool` | (i i)→() |
| `i2c_write_read` | (i i i i)→i | `out_color` | (i i)→() |
| `i2c_aux` | (i i i i i)→i | `out_text` | (i i)→() |
| `spi_transfer` | (i i i i)→i | `out_invalid` | (i)→() |
| `uart_write` | (i i)→i | `param` | (i)→f |
| `uart_read` | (i i i)→i | `param_text` | (i i i)→i |
| `uart_available` | ()→i | `micros` | ()→I |
| `in` | (i)→f | `millis` | ()→i |
| `in_bool` | (i)→i | `delay_us` | (i)→() |
| `in_color` | (i)→i | `armed` | ()→i |
| `in_valid` | (i)→i | `log` | (i)→() |
| | | `store_get` | (i i i)→i |
| | | `store_set` | (i i i)→i |

B registers these with `wasm_runtime_register_natives_raw`. The signature strings use only `i I f` (no `* ~ $`), and B validates pointers itself with `wasm_runtime_validate_app_addr` and `wasm_runtime_addr_app_to_native`.

**Exports:**
- Required: `cz_abi` ()→i32 (must return 1), `drv_init` ()→i32, `drv_poll` ()→i32.
- Optional: `drv_detect`, `drv_write`, `drv_safe` ()→i32; `drv_stop` ()→().
- Other exports (for example `memory`) are ignored.

**Module rules.** B rejects with VM_INVALID; A's self-check in `sdk/src/wasm-rules.mjs` refuses to write:

| Rule | Requirement | Message |
|---|---|---|
| R1 | Magic `\0asm` version 1; ≤ 196,608 bytes | |
| R2 | No start section (id 8): it would run unmetered at instantiation. No data-count section (12). | `start function not allowed` |
| R3 | Exactly one memory, defined (not imported), not shared, limits with max, min = max = 2 pages | |
| R4 | Imports are only functions from `cz` with exactly the types above. No global, table or memory imports. | `unknown import cz.foo` / `import cz.in: wrong type` |
| R5 | Exports as above, with exactly those types | |
| R6 | No bulk-memory opcodes (0xFC 0x08–0x11): `memory.copy` / `memory.fill` count as one instruction and would defeat the budget. No reference types and no SIMD. Allowed beyond MVP: sign-extension, mutable globals, non-trapping float-to-int (0xFC 0x00–0x07). | |
| R7 | `cz_abi()` returns 1. B runs it once at load with a 10,000-instruction limit on a temporary instance. A does not execute it. | |

**SDK compile and link (A):**
- `clang --target=wasm32-unknown-unknown -mcpu=mvp -msign-ext -mmutable-globals -mnontrapping-fptoint -O2 -g0 -ffreestanding -nostdlib -fvisibility=hidden -Werror=date-time -ffile-prefix-map=<pkg>=. -I sdk/include -I sdk/include/libc -I <pkg>/src -c`, one object per source.
- Sources and objects are processed in sorted path order.
- `wasm-ld --no-entry --stack-first -z stack-size=16384 --initial-memory=131072 --max-memory=131072 --strip-all --export-if-defined=cz_abi --export-if-defined=drv_detect … (all 7 names)`.
- Linked with the SDK runtime objects and compiler-rt builtins (`libclang_rt.builtins` for wasm32, from the yowasp resources).
- `cz_alloc` takes its arena from `__heap_base` up to `__heap_end` (fallback: `__builtin_wasm_memory_size(0) * 65536`).
- The same inputs must give byte-identical output in Node, WebKit and Chromium.

### 2.5 Import semantics (C's host callbacks; native and wasm back ends behave the same)

**Owner and bus.**
- Each import reaches only the node's own bus binding: I2C address and mux channel, SPI chip select and settings, or the J40 UART opened at start.
- `cz_i2c_aux` addresses must be in the manifest's `i2c.aux`, else `CZ_ERR_REFUSED`.
- An import of another bus returns `CZ_ERR_UNSUPPORTED`; code logic (`bus: "none"`) gets that for every bus import.

**Lengths and limits.**
- Lengths go from 1 to 256 per direction; anything else is `CZ_ERR_ARGS`.
- I2C goes through `i2cbusXfer` with the new `kI2cXferBig = 256`. `kI2cXferMax = 64` stays for declarative drivers and `i2c.xfer`. The HAL timeout grows to `20 + (wn + rn) / 4` ms.
- `cz_uart_read` waits until `max` bytes arrived or `min(timeout_ms, 100)` ms passed, and returns the count (0 after a timeout).
- `cz_uart_available` returns the bytes waiting.
- `cz_delay_us` is clamped to 20,000 µs. It waits by busy-waiting (on the host it advances the virtual clock) and counts fully as import time.

**Hold (§2.5, code is opaque, so this is stricter than M22).**

While an actuator node is held, these succeed:
- `cz_i2c_read`.
- `cz_i2c_write_read`, and `cz_i2c_aux` with `rn ≥ 1`, when `wn ≤ 1` (a register pointer, then a read).
- `cz_spi_transfer` with `tx == NULL`.
- `cz_uart_read` and `cz_uart_available`.

Every other bus import returns `CZ_ERR_REFUSED`. The exception is the `drv_safe` call, which may send. `cz_armed()` is false while held.

**Inputs, outputs and parameters.**
- `cz_in` returns the linked valid value. When the input is invalid it returns the manifest's `safe[id]`; without one, the last valid value (initially the default). This is the value `captureInputs` already computes in `drv_node.c`.
- `cz_in_valid` says whether the linked value is valid this tick.
- An index out of range, or an output or parameter kind that does not fit, traps (`VM_HOST_TRAP`; native: the call ends as VM_TRAP).
- Outputs keep their value between calls; they are invalid until first set.
- `cz_out_text` is cut to 31 bytes at a UTF-8 boundary.

**Strings in the wasm back end.**
- The VM reads at most 256 bytes of a string.
- For `out_text`, an unterminated string or one running past memory traps.
- For `log`, it is cut.
- For a store key, `CZ_ERR_ARGS`.
- A pointer, or a pointer plus length, outside linear memory traps (`cz_<import>: pointer out of range`).
- Pointer 0 means NULL (for `spi_transfer` tx and rx).

**Log.**
- Lines are cut to 95 bytes and control characters become `?`.
- At most 5 lines per second per instance (burst 5); extra lines are dropped and counted.
- Lines go to the device log as `drv:<id> <node>: …` and to `drv.test`'s `code.log`.

**Store.**
- One store per package id, shared by its instances.
- Keys are `[a-z0-9_]{1,15}`; at most 1024 bytes of values in total.
- Persisted at `/kv/<id>.json` as `{key: base64}` by the link task, at most every 10 s and before sleep or reboot. Removed with `drv.remove`.
- Vector runs, `drv.check` and `drv.test` use a scratch store that starts empty.

**Time.** `cz_micros` and `cz_millis` are the device clock, or the virtual clock in vector runs.

**Results of drv_\* and their node errors:**

| Result | `err_t` | Node error code |
|---|---|---|
| ret ≥ 0 | OK | |
| `CZ_ERR_NACK` / `BUS` / `TIMEOUT` | `ERR_NACK` / `ERR_BUS` / `ERR_TIMEOUT` | |
| `CZ_ERR_REFUSED` | `ERR_REFUSED` | |
| `CZ_ERR_RANGE` | `ERR_RANGE` | |
| other negatives | `ERR_CHECK` | msg `drv_poll returned -42` |
| VM_TRAP / VM_DEAD | `ERR_TRAP` | `trap` |
| VM_BUDGET_* | `ERR_BUDGET` | `budget`, msg `2000000 instructions` or `import time over 150 ms` |
| VM_NO_MEMORY | `ERR_NO_MEMORY` | |
| VM_UNAVAILABLE | `ERR_UNSUPPORTED` | |

`ioErr`: `seq` = `detect|init|poll|write|stop|safe`, `op` = `drv_poll` etc., `msg` = `vm_result_t.msg` cut to 63.

### 2.6 Package manifest (`package-1`), `cz_ports.h`, bundle

**Layout.**
- `drivers/<id>/` or `sdk/examples/<id>/`, containing:
  - `driver.json`
  - `src/*.c`, `src/*.h`
  - `src/cz_ports.h`: generated, **checked in**
  - `<id>.wasm`: generated, **checked in**, reproducible
  - optional `LICENSE*` and `README*`
- `driver.json` carries `"$schema": "../../schema/package-1.schema.json"`.

**Manifest keys.** `additionalProperties: false`; size ≤ 16,384 bytes.

| Key | Rule |
|---|---|
| `driver` (1), `id`, `version`, `name`, `summary`, `search`, `vendor`, `links`, `dashboard` | As in `driver-1` |
| `bus` | Required: `"i2c"`, `"spi"`, `"uart"` or `"none"` |
| `i2c` / `spi` / `uart` | Exactly the object matching `bus`, as in `driver-1`; SPI without `dc`. None for `"none"`. |
| `category` | `"logic"` exactly when `bus` is `"none"`; else `sensor`, `input`, `light`, `io` or `actuator` (never `display`) |
| `period_ms` | Required, integer 10–60000; the poll period of drivers and logic |
| `write` | Optional `{ "min_ms": 0–60000 }` (no `ops`) |
| `params` | ≤ 16. `driver-1` param types plus `{"type":"text","default":"…","max_len":1–31}`. Reserved ids as in `driver-1`. |
| `inputs` | `num`, `bool` or `color`. Inputs plus outputs ≤ 24. |
| `outputs` | `num`, `bool`, `color` or `text` |
| `safe` | As in `driver-1` (input values while invalid) |
| `actuator` | `{moves, safe: [1–4 templates]}`. Only with `category: "actuator"` and a bus; then at least one vector with `safe` is required. |
| `code` | Required: `{ "abi": 1, "wasm_sha256": "<64 lower-case hex>", "native": false? }`. `native: true` lets a bundled copy compile natively; installed copies always run in WAMR. |
| `tests` | Required, at least one (§2.7) |
| Forbidden | `requires`, `vars`, `detect`, `init`, `poll`, `deinit`, `seq`, `display` |

**Ids.** Ports and params match `^[a-z][a-z0-9_]*$`; the package id matches `^[a-z][a-z0-9_]{1,23}$`.

**`src/cz_ports.h`** is generated by A and hand-written by C for its fixture. It is LF-terminated, one `#define` per line, in exactly this order:

```c
// cz_ports.h – generated from driver.json by caznic-driver build; do not edit.
#pragma once
#define CZ_PACKAGE_ID "demo_counter"
#define CZ_PACKAGE_VERSION "1.0.0"
#define CZ_PERIOD_MS 20
#define CZ_NUM_IN 3
#define CZ_NUM_OUT 6
#define CZ_NUM_PARAM 2
#define CZ_IN_<ID> <index in "inputs">     (manifest order)
#define CZ_OUT_<ID> <index in "outputs">
#define CZ_PARAM_<ID> <index in "params">  (instance params addr / mux_ch / cs are not in it)
```

`<ID>` is the id in upper case.

**Bundle `<id>.czpkg`** (A and D each implement read and write; the format is pinned):

```json
{ "czpkg": 1, "id": "demo_counter", "manifest": "<driver.json text, verbatim>",
  "files": { "src/demo_counter.c": "…", "src/cz_ports.h": "…", "LICENSE": "…" },
  "wasm": "<base64 of <id>.wasm>", "sha256": "<hex SHA-256 of the wasm>" }
```

Bundle rules:
- `files` keys match `^(src/[A-Za-z0-9_.-]+\.(c|h)|LICENSE[A-Za-z0-9_.-]*|README[A-Za-z0-9_.-]*)$`.
- At most 64 files and 512 kB of text.
- The wasm is at most 196,608 bytes.
- `sha256` equals SHA-256(wasm) and the manifest's `code.wasm_sha256`; the manifest id equals `id`.
- Writers sort the `files` keys.

### 2.7 Test vectors (C's runner and A's JS reference host must agree)

**Driver packages (bus ≠ none).** Keys as in `driver-1` `$defs/test`; `expect` also takes strings for text outputs. Order of a vector:

1. `params`, `inputs`; the address is the first `i2c.addr`.
2. **detect** runs only when the vector has the key, and needs `drv_detect`.
3. **init** always runs `drv_init`; its transcript is the key's value, or `[]` when the key is absent.
4. **write** runs when the key is present (needs `drv_write`).
5. **poll** runs one `drv_poll` when the key is present.
6. `expect` is checked.
7. **safe** runs when the key is present: the host safe bytes, then `drv_safe` if exported.

Rules for every vector:
- The clock is virtual and starts at 0. Only `cz_delay_us` advances it.
- Each phase must use up its transcript, as in `drv_vectors.c`.

**Line mapping:**
- I2C:
  - `cz_i2c_write` → `w …`
  - `cz_i2c_read` → `r …`
  - `cz_i2c_write_read` → `w …` then `r …` (when rn > 0)
  - `cz_i2c_aux` → the same with `@AA` (for example `w@0C`)
- SPI:
  - tx and rx → `x <tx>` then `r <rx>`
  - tx only → `w <tx>`
  - rx only → `r <n bytes>`
- UART:
  - `cz_uart_write` → `tx …`
  - `cz_uart_read` consumes the next `rx` line, which must have ≤ max bytes; it returns that count (an empty `rx` is a timeout).
  - `cz_uart_available` returns the length of the next line if it is `rx`, else 0, without consuming it.
- A mismatch makes the import return `CZ_ERR_NACK` (I2C) or `CZ_ERR_BUS`. The vector fails with the declarative message style.

**Code logic (bus none).** `{ "name", "params"?, "steps": [ { "inputs"?, "after_ms", "expect"? } ] }`:

1. Fresh instance; params set; inputs at their defaults and valid; clock 0; empty store.
2. `drv_init` runs.
3. For each step:
   - Merge `inputs` (`null` makes an input invalid).
   - On the first step, or if any input changed, run `drv_write` once if it is exported.
   - Then `after_ms / period_ms` times: advance the clock by `period_ms`, then run `drv_poll`.
   - Compare `expect`.
4. `after_ms` is an integer ≥ 0 and a multiple of `period_ms`.
5. A trap, an exhausted budget or a negative return fails the vector with `step <k>: drv_poll: <msg>`.

**Expect values.** A number, `[v, tol]`, a bool, a string, or `null` (invalid).

### 2.8 Protocol changes (C implements, D consumes; the orchestrator documents them in PROTOCOL.md)

**`hello`:**
- `caps` gains `"code"` when `vmAvailable()`.
- New `code: {abi: 1, budgets: {"drv_detect":[2000000,150], "drv_init":[20000000,2000], "drv_poll":[2000000,150], "drv_write":[2000000,150], "drv_stop":[500000,100], "drv_safe":[500000,100]}}`, present with `"code"`.
- `limits`: `xfer` 196608 (was 65536), `wasm_bytes` 196608, `code_packages` 4, `code_nodes` 6.

**`xfer.put` `{size 0–196608, crc, sha256?}`** returns `{x, chunk, have?}`.
- `have: true` means the slot is already complete. The app skips `xfer.data` and passes `x` to the consumer.
- It is given when a source matches `sha256`, `size` and `crc`:
  - the one-entry RAM cache, which holds the last wasm consumed by `drv.check`, `drv.test` or `drv.install`;
  - or an installed `/drv/<id>.wasm` whose manifest names that hash (read into the slot).
- Consumers keep their own caps: configurations 32,768, manifests 16,384 (`too_large`), wasm 196,608.

**`drv.check`, `drv.test`, `drv.install`:**
- New arg `wasm` (handle). It is required with a code manifest given as `x` (`bad_args` "wasm"). With a declarative manifest it is `bad_args`.
- Errors:
  - `invalid_driver` with path `/code/wasm_sha256` for a hash mismatch, or path `/code` for a refused module (`msg` = `vm_result_t.msg`).
  - `unsupported` when the build has no VM and the package is not compiled in natively.
- `drv.check` result adds `code: {bytes, sha256, exports: [...], use: {"drv_init": {insns, host_ms}, …}}`, the maxima over its vectors.
- `drv.test` result adds `code: {backend: "wasm"|"native", use: {fn: {insns, host_ms}}, log: [..≤16], log_dropped}`.
  - For code logic, `addr` is not needed, `trace` is `[]`, and polls are spaced by `period_ms`.
  - Actuators: refused while held (as in M22). At the end, the host safe bytes go out, then `drv_safe` (traced, phase `safe`).
  - The link task blocks: the app uses a 30 s timeout for code packages.
- `drv.install` writes `/drv/<id>.wasm`, then `/drv/<id>.json`. It returns `storage` when free space is less than wasm + manifest + 8 kB. An actuator needs passing vectors (as in M22).

**Other commands:**
- `drv.list` items add `code?: "wasm"|"native"` and `bytes?`.
- `drv.read {id, part?: "manifest"|"wasm"}`: `wasm` returns `{x, size, crc, sha256}`. A native-only package gives `not_found` for `wasm`.
- `drv.remove` also deletes `/drv/<id>.wasm` and `/kv/<id>.json`.
- `graph.status` node entries add `code?: {insns, host_ms, backend}`: the maxima of polls and writes over the last 10 s.

**Node error codes** (`err.code` in node events, `graph.status`, `drv.test`): new `trap`, `budget`, `stopped`.

**Validation (`graph.load`), rule `limits`:**
- `More than 6 code blocks (n)`.
- `More than 4 code packages (n)`.
- `<type> runs natively and can be used once`.
- Code nodes also count against the existing 8 driver nodes.

### 2.9 Catalog descriptor and categories

**Node type and category.**
- Node type is `drv:<id>`.
- `category`: `"custom"` for bus none, `"device"` otherwise.
- `g_nodeCategories` gains `"custom"`, and the app's `NodeCategory` too.

**`driver` block:**
- The usual `id, version, kind, vendor, links` and bus object.
- `kind` includes `"logic"`.
- `actuator: {moves}`.
- `commands: true` for every code package with a bus (code is opaque).
- `code: {abi: 1, backend: "wasm"|"native", bytes, sha256, period_ms}` (`bytes` 0 and `sha256` "" for native).

**Resources.** As in declarative drivers, plus aux addresses; none for logic.

**Hooks.**
- `detect` hook: NULL, so i2c.scan does not run code.
- `probe`: I2C address probe only, synchronous.

### 2.10 iosched hand-off (C; internal, but these are the rules the tests check)

**Pending hooks.**
- `start`, `poll` and `write` hooks may return `ERR_PENDING`. iosched then sets `node_ctx.ioBusy` to that hook, calls the same hook again on each later step (without `clearErr`), and handles the final result as if it had come at once.
- While busy, no other hook of the node runs except `safe` (hold) and `stop` (retire).
- `safe` and `stop` never block: they send host bytes synchronously and post VM work without waiting.

**Traps and budgets.** `ERR_TRAP` or `ERR_BUDGET` from start, poll or write is handled at once, without counting towards `kIoMaxFails`:
1. Node `error`.
2. Actuators get `io->safe`, which sends the host bytes only, since the instance is dead.
3. `ioPhase = START`; retry after `kIoRetryErrorMs` (5 s) with a new instance.
4. `ioTraps++`; at `kIoMaxTraps = 3` set `ioOff`: code `stopped`, msg `<op>: <reason>, 3 times in a row`, nothing more runs.
5. A successful poll resets `ioTraps`. A graph swap clears `ioOff` and `ioTraps`, carried nodes included.

**Hold.** `holdActuator` sends `safe` when the node runs **or is busy**. The order inside `safe`:
1. Set `held` (atomic).
2. Send the host safe bytes from the io task.
3. Post `drv_safe` if the instance is alive and exports it.

A start that ends with `ERR_REFUSED` while held stays in the START phase without an error.

**Jobs and node state.**
- Jobs never touch `node_ctx`. They work on a C-owned pool of 7 code instances. Each pool entry holds:
  - the bus binding;
  - snapshots of inputs and params taken when the job is posted;
  - staged outputs;
  - the result.
- The io task copies the results back when the hook resumes.
- Retire while busy: the stop hook queues a STOP job behind the pending one. For a busy or held actuator, the host safe bytes go out first. The pool entry outlives the retired graph.

**Work queue** (`driver/drv_work.c`):
- FIFO.
- Device: the `drvvm` task `{ "drvvm", drvvmStep, 2, 10, 1, 24576 }` runs all queued jobs per step. `core_platform_t.vmTask = true` on the device.
- Simulator, tests and tools: inline. A test can switch to queued mode and step the queue by hand.
- Link-task commands post a job and poll for completion (1 ms sleeps).
- All VM and WAMR calls happen inside jobs only.

**Modules.**
- Loaded in START jobs from `/drv/<id>.wasm`; the SHA-256 is verified against the manifest.
- Cached by `(id, sha256)` with reference counts and freed at refcount 0. FIFO order puts the old graph's STOPs before the new graph's STARTs.

**Timing of code logic.** Outputs computed from the inputs of tick k reach the graph at tick k + 1 or later. The editor says "updates every N ms, one step behind".

### 2.11 Device files and limits

**Files:**
- `/drv/<id>.json` (≤ 16,384 B) and `/drv/<id>.wasm` (≤ 196,608 B). The wasm is written first and removed last; an orphan wasm is deleted at boot.
- `/kv/<id>.json`.

**Limits:**
- Installed drivers: 48 in total, packages included.
- Loaded packages ≤ 4 and code nodes ≤ 6 (validation), plus one test slot.
- Linear memory is exactly 128 kB per instance. The VM's PSRAM is capped at `kVmHeapMax`. The `halMemAlloc` rule widens to "boot, link and drvvm tasks".

**Bundled packages.**
- Bundled code packages are native only: `drivers/<id>/` with `code.native: true`, compiled by `native_packages.cmake`.
- M23 ships no bundled package; the first is in M24.

### 2.12 Where tests and tools get a `.wasm`; the gate

**Checked-in artifacts.** No CMake or ctest step runs Node or a wasm compiler; tests only read files under `CAZNIC_ROOT`:

| Artifact | Made by |
|---|---|
| `sdk/examples/{demo_counter,demo_servo}/<id>.wasm` | A; CI rebuilds and compares |
| `sim/tests/vm/*.wat` → `*.wasm` | B, with `sim/tests/vm/build.sh` (`npx --yes -p wabt@1.0.39 wat2wasm`) |
| `sim/tests/packages/t_sum/{t_sum.wat, t_sum.wasm}` | C, with wabt; `src/t_sum.c` is the same logic natively |

**Tools.**
- `caznic-tool` reads `<dir>/<id>.wasm`.
- `driver build` spawns `node $CAZNIC_ROOT/sdk/bin/caznic-driver.mjs build`.

**The gate.**
- C provides `bool testCodeReady(const char *what)` in `sim/tests/support/test_env.c`. It needs `vmAvailable()` plus the named files.
- Normally it does `TEST_IGNORE_MESSAGE`. With `CAZNIC_REQUIRE_CODE=1` it fails instead.
- D's guarded Vitest cases use `it.runIf(...)` and fail when `CAZNIC_REQUIRE_CODE=1` and the preconditions are missing.

### 2.13 `app/src/platform.ts` additions (verbatim, Phase 0)

```ts
/** Files of a code package by path relative to the package ("driver.json", "src/demo.c"). */
export type PackageFiles = Record<string, string>;

/** A compiler message as clang prints it ("src/a.c:12:3: error: …"). */
export interface BuildDiagnostic {
  file: string;
  line?: number;
  col?: number;
  severity: 'error' | 'warning' | 'note';
  msg: string;
}

/** The result of compiling a code package (proposal §1.6). */
export interface DriverBuild {
  ok: boolean;
  /** driver.json with code.wasm_sha256 set to the new module; the input text when !ok. */
  manifest: string;
  /** The generated src/cz_ports.h. */
  portsHeader: string;
  /** The module; absent when !ok. */
  wasm?: Uint8Array;
  /** Lower-case hex SHA-256 of wasm. */
  sha256?: string;
  diagnostics: BuildDiagnostic[];
  /** Compiler output as text. */
  log: string;
  ms: number;
}
```

Inside `interface Platform`:

```ts
  /** Compiles a code package (desktop only). Absent where building is not available. */
  buildDriver?: (files: PackageFiles) => Promise<DriverBuild>;
```

### 2.14 Command-line tools

**`node sdk/bin/caznic-driver.mjs` (A):**
- `build <dir> [--check] [--bundle <file>] [--json]`:
  - Writes `src/cz_ports.h` and `<id>.wasm`, and sets `code.wasm_sha256`. Only that value is edited in the text; a missing `code` block is an error naming the line to add.
  - `--check` builds in memory, compares and writes nothing.
- `bundle <dir> -o <file>` and `unbundle <file> -o <dir>`.
- Exit codes: 0 ok, 1 problems, 2 usage.

**`caznic-tool driver` (C; `<dir>` may also be the path of `driver.json`):**
- `driver check <dir> [--json]`: manifest rules, wasm rules, vectors on WAMR. Prints the `drv.check` result shape.
- `driver test <dir> [--backend wasm|native|both] [--json]`: vectors on the chosen back ends. Native and both need the package compiled in; otherwise it fails with "not compiled in: configure with -DCAZNIC_NATIVE_EXTRA=<dir>". The output is `{backends: {wasm: {tests, use}, native: {…}}}`.
- `driver build <dir> [--bundle <file>]`: spawns the A CLI, then runs `check`.
- Exit codes: 0, 1 or 2.

## 3. Work packages

### A: SDK, toolchain, spike, examples, schema

**Creates:**
- `sdk/package.json` (fill it in):
  - dependencies: `"@yowasp/clang": "21.1.4-3"` (exact);
  - devDependencies: `@playwright/test ^1.65.2`;
  - `"test": "node --test test/"`;
  - exports `.` → `./src/index.mjs`.
- `sdk/index.d.ts`, `sdk/README.md` (authoring, flags, licences).
- `sdk/src/{index,build,ports,bundle,wasm-rules,sha256}.mjs`. `sha256` uses WebCrypto (`crypto.subtle`, works in Node 22 and in browsers).
- Library API:
  - `buildPackage(files): Promise<DriverBuild>` (the same shape as §2.13)
  - `generatePortsHeader(manifestObj)`
  - `packBundle({manifest, files, wasm})` / `unpackBundle(text)`
  - `checkModule(bytes)`, which runs R1–R6
  - `sha256Hex(bytes)`
- `sdk/bin/caznic-driver.mjs`.
- `sdk/include/libc/{string.h, math.h, stdlib.h}` (wasm builds only).
- `sdk/runtime/`:
  - `string.c`: memcpy, memset, memmove, memcmp, strlen, strcmp, strncpy.
  - `cz_fmt.c`.
  - `cz_alloc.c`: wasm uses `__heap_base`..`__heap_end`; natively a static `CZ_NATIVE_ARENA` (default 65536).
  - `cz_abi.c` (wasm only).
  - `musl/`: float math from musl v1.2.6 (at least sinf cosf tanf asinf acosf atanf atan2f sqrtf expf logf log10f powf fabsf floorf ceilf roundf truncf fmodf hypotf fminf fmaxf copysignf), plus `COPYRIGHT` and a README with the ref.
- `sdk/examples/demo_counter/**` and `sdk/examples/demo_servo/**` (below), with `.wasm` and `cz_ports.h` checked in.
- `sdk/test/*.test.mjs`.
- `sdk/spike/` (harness, `run.mjs`, `REPORT.md`).
- `schema/package-1.schema.json`.
- `shells/desktop/src/driver-build.ts`: implements `buildDriver` with a lazy `import('@caznic/sdk')`.

**Modifies:**
- `shells/desktop/src/main.ts`: sets `platform.buildDriver`.
- `shells/desktop/vite.config.ts`: `optimizeDeps.exclude: ['@yowasp/clang']`.
- `shells/desktop/src-tauri/tauri.conf.json`: only if the CSP blocks it.
- `tools/check-drivers.mjs`:
  - also `drivers/*/driver.json` and `sdk/examples/*/driver.json`;
  - ajv with `package-1`;
  - rebuild with `--check` (reproducibility, `cz_ports.h`, hash);
  - `caznic-tool driver check --json`, skipped with `--no-device-check`;
  - excludes `sim/tests/packages`.
- Root `package.json` scripts, `package-lock.json`, `.gitignore`.

**Example `demo_counter`** (bus none, `category` logic, `period_ms` 20):
- params: `gain` (num, default 1, −100…100, live), `prefix` (text, default `"n="`, max_len 8).
- inputs: `in` (num 0), `reset` (bool false), `fault` (num 0).
- outputs: `out` (num), `count` (num), `label` (text), `even` (bool), `writes` (num), `last` (num).
- `drv_init`:
  - `count = 0`, `writes = 0`;
  - `last` = `cz_store_get("last")` as int32, else invalid;
  - logs one line.
- `drv_write`: `writes++`, then sets the output.
- `drv_poll`:
  - `count = reset ? 0 : count + 1`;
  - `out = in * gain`;
  - `label = prefix + count`;
  - `even = count % 2 == 0`.
- `drv_stop`: stores `"last" = count`.
- Faults, wasm builds only (`#ifdef __wasm__`; natively they return `CZ_ERR_RANGE`):
  - 1: endless loop in `drv_poll`
  - 2: read at 0x30000 (out of bounds)
  - 3: 8 × `cz_delay_us(20000)`
  - 4: return `CZ_ERR_RANGE`
- Vector "counts and scales": params `{gain: 2}`; three steps:

  | Step | inputs | after_ms | expect |
  |---|---|---|---|
  | 1 | `{in: 1.5}` | 60 | `{out: 3, count: 3, label: "n=3", even: false, writes: 1, last: null}` |
  | 2 | `{reset: true}` | 20 | `{count: 0, writes: 2}` |
  | 3 | `{reset: false}` | 40 | `{count: 2, label: "n=2", even: true, writes: 3}` |

**Example `demo_servo`** (bus i2c, actuator, `period_ms` 100, `write.min_ms` 20):
- `i2c.addr`: the same list as `drivers/pca9685_servo.json`.
- params `min_ms` and `max_ms` as there.
- inputs: `angle` (num 90), `fault` (num 0).
- output: `mode1` (num).
- `actuator: {moves: "the demo servo", safe: ["FD 10"]}`.
- `drv_detect`: `write_read 02→E2` and `05→E0`, else `CZ_ERR_CHECK`.
- `drv_init`: `00 10`, `FE 79`, `00 20`, `cz_delay_us(1000)`, `01 04`.
- `drv_write`: `06 00 00 <p:u16le>` with `p = round((min_ms + clamp(angle,0,180)/180*(max_ms-min_ms))*204.8)`.
  - Faults (wasm only): 1 = endless loop, 2 = out-of-bounds read.
- `drv_poll`: `write_read 00` → `mode1`.
- `drv_stop`: `00 10`.
- `drv_safe`: `00 10`.
- Vectors:
  - **"center"**: detect `["w 02","r E2","w 05","r E0"]`; init `["w 00 10","w FE 79","w 00 20","w 01 04"]`; inputs `{angle: 90}`; write `["w 06 00 00 33 01"]`; poll `["w 00","r 20"]`; expect `{mode1: 32}`; safe `["w FD 10","w 00 10"]`.
  - **"clamped"**: inputs `{angle: 200}`; the same init; write `["w 06 00 00 9A 01"]`; safe `["w FD 10","w 00 10"]`.

**Spike, done first.** `sdk/spike/run.mjs` builds `demo_counter` in Node, in Playwright WebKit (stands in for WKWebView) and in Playwright Chromium (stands in for WebView2).
- Pass:
  - byte-identical wasm everywhere;
  - cold build ≤ 30 s and warm ≤ 5 s on this Mac;
  - no JSPI or COOP/COEP requirement, or a stated Tauri-side fix.
- The report records times, peak JS heap and any failure.
- On failure, A finishes everything else. The report recommends the Node-side path (§5, item 7).

**Off-limits:** `app/**`, `firmware/**`, `sim/**`, `docs/**`, frozen files.

**Done when:**
- `npm ci && npm test -w @caznic/sdk` passes. That covers:
  - `ports.test` (header text exact for both examples)
  - `bundle.test` (roundtrip, rule violations)
  - `build.test` (a tiny package; diagnostics parsed from a syntax error)
  - `module-rules.test` (each example passes `checkModule`; hand-made bad modules fail R2, R3, R4 and R6)
  - `vectors.test`: a JS reference host on Node's WebAssembly runs both examples' vectors per §2.7, I2C and logic only, without metering
- `node sdk/bin/caznic-driver.mjs build --check sdk/examples/demo_counter` and the same for `demo_servo` exit 0.
- `node tools/check-drivers.mjs --no-device-check` exits 0.
- `node sdk/spike/run.mjs` writes `REPORT.md` with pass or fail per engine.
- `cd shells/desktop && npx tsc --noEmit -p tsconfig.json && npx vite build` succeeds, with the yowasp assets in lazily loaded chunks only.

### B: WAMR and the VM

**Creates or owns:**
- `firmware/components/wamr/**`:
  - `CMakeLists.txt` with three branches:
    - ESP-IDF: `idf_component_register`, with PUBLIC `CAZNIC_HAVE_WAMR=1` and the include dir of `wasm_export.h`, and no `-Werror` for WAMR sources;
    - host: static `caznic_wamr`, with PUBLIC `CAZNIC_HAVE_WAMR=1`;
    - Emscripten: the same as host.
  - Sources and definitions are listed explicitly, without `runtime_lib.cmake`'s directory-wide `add_definitions` or the `-m32` side effect.
  - `wasm-micro-runtime/`: the vendored subset of WAMR-2.4.6 with LICENSE.
  - `platform/caznic/` (`platform_internal.h`, `caznic_platform.c`, `shared_platform.cmake`):
    - `os_malloc` / `os_realloc` / `os_free` → `memAlloc(MEM_BIG)` with a size header;
    - no-op mutexes;
    - `os_thread_get_stack_boundary` returns NULL;
    - `os_printf` → `logWrite`;
    - `os_mmap` → aligned `memAlloc(MEM_BIG)`;
    - time from the HAL.
  - `patches/0001-metering-writeback.patch`: write `instructions_left` back to the exec env at every interpreter exit.
  - `vendor.sh`:
    - shallow-clones the tag and checks `rev-parse HEAD == 0fa421193212b3fb45c7f59ec53662cc2851fcc7`;
    - copies the listed paths and applies the patches;
    - `--verify` diffs against the tree.
  - `README.caznic.md`: tag, commit, paths, patches, every define, licence, measured sizes and speeds.
- WAMR settings:
  - fast interpreter only; `WASM_ENABLE_INSTRUCTION_METERING=1` (`#error` without labels-as-values);
  - `BULK_MEMORY=0`, `REF_TYPES=0`; SIMD, GC, tail calls, exceptions, threads/shared memory, multi-module, AOT, JIT, WASI, libc-builtin all 0;
  - software bounds checks (`WASM_DISABLE_HW_BOUND_CHECK=1`, `WASM_DISABLE_STACK_HW_BOUND_CHECK=1`);
  - `WASM_MEM_ALLOC_WITH_USAGE=1` with `Alloc_With_Allocator`;
  - instantiation with `max_memory_pages = 2` and app heap 0;
  - the exec env's wasm stack is B's choice (record it).
- `firmware/components/core/vm/drvvm.c` (plus more `vm/*.c` if wanted): implements §2.1, §2.4 and the wasm side of §2.5.
  - Per import: length check, then pointer validation, then the host callback, timed with `nowUs` minus `waitUs`.
  - Over budget: `wasm_runtime_set_exception("import time over N ms")`, giving VM_BUDGET_TIME.
  - The instruction limit is set per call, and `insns` is read back through the patch.
  - The exception "instruction limit exceeded" gives VM_BUDGET_INSNS; any other exception gives VM_TRAP.
- `sim/tests/test_vm.c`, `sim/tests/vm/*.wat`, `*.wasm`, `build.sh`.
- `sim/wasm/test-vm.sh`: builds `test_vm` with Emscripten as a Node program (option `CAZNIC_EM_TESTS` in `sim/CMakeLists.txt`, `-sNODERAWFS=1 -sEXIT_RUNTIME=1`) and runs it.

**Modifies:** `sim/CMakeLists.txt` (Emscripten test option), `tools/ensure-sim.mjs` (watch `firmware/components/wamr`).

**Emscripten spike, done first.**
- Pass: `sim/wasm/test-vm.sh` is green; metering stops `for(;;)`; at least 20 M instructions/s under Node on this Mac.
- Record the growth of `caznic-sim.wasm` and the native host speed.

**Off-limits:** everything outside the list above; frozen files.

**Done when:**
- `sim/run-tests.sh` and `sim/run-tests.sh --asan` pass, including `test_vm` with these cases:
  - Rejections: `rejects_start_section`, `rejects_memory_not_two_pages`, `rejects_growable_memory`, `rejects_imported_memory`, `rejects_unknown_import`, `rejects_wrong_import_type`, `rejects_missing_export`, `rejects_wrong_abi`, `rejects_bulk_memory`.
  - Feature acceptance: `accepts_sign_ext_and_sat_trunc`.
  - Calls and budgets: `calls_and_results`, `missing_optional_export`, `loop_hits_instruction_budget` (with `dead_after_budget`), `insns_reported` (a known loop's count within ±2 %), `import_time_budget` (8 × 20 ms of fake delay gives VM_BUDGET_TIME), `bus_wait_not_charged`.
  - Traps: `out_of_bounds_traps`, `unreachable_traps`, `stack_overflow_traps`, `bad_pointer_traps`, `host_trap_request`, `unterminated_text_traps`.
  - Imports: `every_import_reaches_host` (all 26 with argument and result types, including i64 and f32), `xfer_over_256_is_args`.
  - Instances and memory: `instances_isolated`, `heap_accounting` (`vmHeapUsed` ≥ 128 kB per instance and back to baseline; `memLiveBlocks` unchanged after `vmShutdown`), `limits_5_modules_7_instances`, `heap_cap`.
- `sim/wasm/test-vm.sh` passes, and `sim/wasm/build.sh` builds with WAMR.
- `cd firmware && ./build.sh && ./build.sh size`: the image is ≤ 1.40 MB; the delta is recorded.
- `firmware/components/wamr/vendor.sh --verify` exits 0.

### C: firmware runtime, protocol, native back end, caznic-tool

**Creates:**

*Firmware core, `firmware/components/core/`:*
- `driver/drv_code.{c,h}`: the node adapter `g_drvCodeNodeType`, the instance pool, the host callbacks, jobs, hold and stop.
- `driver/drv_work.{c,h}`: the queue.
- `driver/drv_native.{c,h}`: the native back end; all `cz_*` as C functions on the current instance, with time accounting; one instance per native package.
- `driver/drv_codevec.{c,h}`: §2.7 for both back ends.
- `driver/native_packages.cmake`:
  - `caznic_native_packages(<target>)`;
  - cache vars `CAZNIC_NATIVE_PACKAGES` (default: `drivers/*/` with `"native": true`) and `CAZNIC_NATIVE_EXTRA` (default, host and not Emscripten: the `sdk/examples/*` and `sim/tests/packages/*` dirs with a `driver.json`);
  - per package, a `-include` rename header for `drv_*` and `cz_alloc` → `cz_n_<id>__*`;
  - `sdk/runtime/cz_alloc.c` compiled per package and `cz_fmt.c` once;
  - no `-Werror` on package sources;
  - a generated table `{id, manifest text, dir (host), fns}`, where EXTRA entries are not registered in the catalog.
- `services/kvstore.{c,h}`.

*Tests and tools:*
- `sim/tests/test_code_load.c`, `test_code_vectors.c`, `test_code_node.c`, `test_proto_code.c`, `test_code_parity.c`, `test_code_e2e.c`, `test_kvstore.c`, `test_sha256.c`.
- `sim/tests/packages/t_sum/**`: logic, inputs `a` and `b`, outputs `sum` and `polls`, with C, WAT and wasm.
- `sim/tool/tool_pkg.c`.

**Modifies:**

*Firmware core, `firmware/components/core/`:*
- `CMakeLists.txt` (the ESP side of native packages).
- `include/caznic/core.h`: `drvvmStep`, `core_platform_t.vmTask`.
- `include/caznic/limits.h`.
- `base/codec.{c,h}`: SHA-256 and hex.
- `base/err.{c,h}`.
- `hal/hal.h`: `halSpiXferEx(dev, tx, rx, n, keepCs)`; the wider `halMemAlloc` rule.
- `services/{i2cbus,spibus,uartport,storage}.{c,h}`: `kI2cXferBig`, keep-CS, `uartportAvailable`, binary file read/write/remove/size.
- `graph/{iosched.c,iosched.h,node.h,validate.c,descriptor.c,runtime.c}`.
- `driver/{drv_model.h,drv_load.c,drv_desc.c,drv_registry.{c,h},drv_exec.{c,h},drv_test.c,drv_vectors.c}`.
- `link/{cmd_drv.c,cmd_sys.c,cmd_graph.c,xfer.{c,h},cmd_xfer.c}`.
- `system/core.c`: `vmInit`, `vmShutdown`, queue mode, `kvstoreStep` in `linkStep`, store flush before sleep.

*Ports and firmware main:*
- `firmware/components/port_esp32/{hal_spi.c,hal_i2c.c}`.
- `firmware/main/{tasks.c,main.c}`.

*Simulator and tests:*
- `sim/port_host/{hal_host.c,sim_device.c,sim_cmds.c,fake_j40.c}` as needed.
- `sim/tests/support/test_env.{c,h}`: `testCodeReady`.
- Existing tests whose expectations change: `test_xfer.c`, `test_proto.c`, `test_proto_drv.c`, `test_actuator.c`.
- `sim/tool/{caznic_tool.c,tool.h}`.

**Off-limits:** `vm/drvvm.h`, `vm_common.c`, `vm_stub.c`, `vm/drvvm.c`, `firmware/components/wamr/**`, `sim/CMakeLists.txt`, `app/**`, `sdk/**`, `shells/**`, `schema/**`, `tools/**`.

**Done when:**
- `sim/run-tests.sh` and `--asan` pass, with these covered:
  - `test_code_node` (inline and queued): `pending_start_then_run`, `hold_during_pending_init_sends_safe_first`, `held_sends_refused_reads_live` (with the §2.5 table), `drv_safe_may_send`, `retire_while_busy`, `budget_time_error_then_retry_5s`, `stopped_after_three`, `traps_reset_by_poll`, `logic_one_tick_late`, `store_persists_across_reload`, `validation_limits_6_4_native_once`.
  - `test_code_load`: every manifest rule of §2.6.
  - `test_code_vectors`: `t_sum` and inline native packages, logic steps and I2C/SPI/UART transcripts.
  - `test_proto_code`: hello caps, limits and code; `xfer.put` `have` from the RAM cache and from an installed file; `drv.check`/`test`/`install`/`list`/`read`(`part` wasm)/`remove` with packages and every error of §2.8; descriptor fields; `graph.status` code.
  - `test_kvstore`, `test_sha256` (the FIPS 180-2 vectors).
- Tests that need wasm go through `testCodeReady`.
- `cd firmware && ./build.sh` passes (stub VM in this worktree).
- `sim/out/host/caznic-tool driver test sim/tests/packages/t_sum --backend native` exits 0.
- The `check_layers` test passes.

### D: app

**Creates:**
- `app/src/device/package.ts`: bundle read/write (§2.6), `sha256Hex` (WebCrypto), and a package header (`id`, `name`, `bus`, `addr`, `moves`, `bytes`, `sha256`).
- `app/src/ui/editor/SourceView.tsx`: a read-only, tabbed file view.
- Tests: `app/src/device/package.test.ts`, `app/src/device/transfer.test.ts`.

**Modifies:**
- `protocol/messages.ts`: all of §2.8 and §2.9:
  - `HelloResult.code`, `NodeCategory += 'custom'`, `DriverInfo.code`, `kind` `'logic'`;
  - list items, check and test `code`, `PutResult.have`, the `drv.read` `sha256`, `graph.status` `code`;
  - `BusTrace.phase += 'safe'` if missing.
- `device/transfer.ts`: `uploadBytes(client, bytes, {sha256}) → {x, skipped}`.
- `device/session.ts`: `sendPackage(cmd, manifest, wasm, args, schema, timeoutMs = 30000)` and a bytes download.
- `device/drivers.ts`: the library stores bundle text for packages; `driverHeader` reads bundles; `reachText` follows the wording below.
- `model/reach.ts`: code packages; `commandsSentence` names the bus ("on Qwiic" or "on J40").
- `model/catalog.ts`: `custom` → "Custom blocks", placed after Logic.
- `api/commands/drivers.ts`:
  - `drivers.build`: `{files}` or `{id}`; uses `platform.buildDriver`, else `unsupported` "Building needs the desktop app or `caznic-tool driver build`"; stores the bundle in the library; returns `{ok, id, bytes, sha256, diagnostics, ms}`, never the wasm.
  - `validate`, `test` and `install` accept `bundle` (the `.czpkg` text) or a library `id` of a package, and send through `sendPackage`.
  - `get` returns manifest, sources, sha and size.
  - `export` saves `<id>.czpkg`.
  - `open_file` accepts `.json,.czpkg`.
  - `list` marks packages.
- UI: `ui/editor/{Palette,NodeView,Inspector,CategoryGlyph}.tsx`, `ui/device/DriversTab.tsx`, `ui/strings.ts`:
  - a "custom" mark on every descriptor with `driver.code`;
  - logic nodes show "updates every N ms, one step behind";
  - Expert Inspector: backend, size, version, short sha, and limit use (`graph.status` code against hello budgets);
  - "View source" from the library bundle with the same sha, else "The source is not on this computer. Import the package file to see it."
- `test/fake-device.ts`: `xfer.put` `have` and `drv.*` with `wasm`.
- `api/api.test.ts`, `model/reach.test.ts`.
- `api/sim.integration.test.ts`: a new describe block "code packages on the simulated device", guarded per §2.12:
  - install `demo_counter` from `sdk/examples` via `sendPackage`;
  - the second upload is skipped through `have`;
  - load a graph, `count` rises;
  - set `fault` 1, the node error is `budget`.

**Install dialog wording (§2.5).** Tests assert these exact strings, and that no package text contains "sandbox":
- **Bus none:** "{name} runs its own code. It only reads its inputs and sets its outputs, within a fixed memory and time limit per step."
- **I2C:** "{name} runs its own code and can command the module at I2C address {addrs joined with 'or'} on Qwiic: it decides itself what it sends there."
- **SPI / UART:** "{name} runs its own code and can command the module on J40 ({SPI|UART}): it decides itself what it sends there."
- **Actuator:** the existing moves sentence, then the bus sentence, then "If its code fails or runs too long, the device stops its traffic and sends the safe bytes."

**Off-limits:** `app/src/platform.ts`, `app/src/assets/catalog.json`, `firmware/**`, `sim/**`, `sdk/**`, `shells/**`, `tools/**`, `docs/**`, `package-lock.json`.

**Done when:** in `app`, `npx vitest run`, `npm run typecheck -w @caznic/app` and `npm run lint -w @caznic/app` pass. The new and changed tests cover:
- bundle roundtrip and rules;
- the SHA-256 known vector;
- an upload skipped on `have`;
- `sendPackage` argument shape;
- `drivers.build` unsupported without a hook, and success with a fake hook;
- install, validate and test with `bundle` against the fake device;
- dialog strings;
- the Palette "Custom blocks" category;
- `commandsSentence` for I2C.

## 4. Integration (orchestrator)

1. Merge in the order B, C, A, D into `caznic-os`. Ownership makes the merges conflict-free; any conflict is a contract breach.
2. Run `npm ci`, `sim/run-tests.sh` and `sim/run-tests.sh --asan`, then `CAZNIC_REQUIRE_CODE=1 sim/run-tests.sh`. The last one must show 0 ignored, which guarantees `test_code_parity` and `test_code_e2e` ran.
3. Run `node sdk/bin/caznic-driver.mjs build --check sdk/examples/demo_counter` and the same for `demo_servo`. Then run `npm run check:drivers` (full, including `caznic-tool driver check`).
4. Run `sim/out/host/caznic-tool driver test <dir> --backend both` for `demo_counter`, `demo_servo` and `sim/tests/packages/t_sum`. All must pass; this is the native-versus-wasm parity run.
5. **End-to-end chain** (`test_code_e2e`, sim harness, fake register device at 0x40 with reg 2 = E2 and reg 5 = E0):
   1. hello has `code`.
   2. Upload and `drv.install` `demo_servo`; reinstalling with `force` gets `have: true`.
   3. Load a graph with `angle` 90, armed preview: regs `06..09` = `00 00 33 01`, `mode1` = 32, state ok.
   4. STOP: `FD 10` then `00 10` go out; `mode1` stays live (16); no write reaches the device; the release brings init and write again.
   5. `fault` = 1: `budget` (seq write); `FD 10` goes out at once; the node is `error`; after 5 s virtual time it retries; the third time gives `stopped`.
   6. `demo_counter` with `fault` = 2 gives `trap`; a reload brings `last` back from the store.
6. Run `node tools/ensure-sim.mjs --force`, `sim/wasm/test-vm.sh`, and `cd app && CAZNIC_REQUIRE_CODE=1 npx vitest run` (no skipped code tests). Then `npm run typecheck`, `npm run lint` and `npm test`.
7. Firmware: `cd firmware && ./build.sh && ./build.sh size` must give ≤ 1.40 MB. Once, not committed: `idf.py -DCAZNIC_NATIVE_PACKAGES=<abs>/sdk/examples/demo_counter build` must link.
8. `node tools/gen-catalog.mjs`: only the `custom` category may change.
9. Write the docs:
   - `docs/PROTOCOL.md`: §2.8.
   - `docs/DRIVERS.md`: a section with id `code`, for `drivers_guide`; flow, API, budgets, hold rules, vectors.
   - README licence line: WAMR Apache-2.0 WITH LLVM-exception, musl MIT, compiler-rt in every built module.
   - PLAN milestone status.
10. Manual checks to ask the user for:
    - `npm run dev:desktop` on macOS (real WKWebView), and `drivers_build` over MCP;
    - the same on Windows (WebView2);
    - a PCA9685 with `demo_servo`: STOP hold, and a trap sending `FD 10`;
    - the 4 MB board flashing and boot.

## 5. Risks and open points, with recommendations

1. **Metering in WAMR 2.4.6.**
   - **Risk:** the limit works only on the labels-as-values dispatch, and the instructions used are not reported.
   - **Recommendation:** pin 2.4.6 with the write-back patch, `#error` without labels-as-values, and the `insns_reported` test. Offer the patch upstream later. The ESP registry component (2.4.0~1, no metering option) stays unused.
2. **Unbounded single instructions.**
   - **Risk:** bulk memory would make one instruction do unbounded work.
   - **Recommendation:** disable it in WAMR, compile the SDK with `-mcpu=mvp`, and reject it under R6. `memory.grow` is harmless at max = min.
3. **WAMR inside the Emscripten simulator.**
   - **Risk:** computed goto becomes a `br_table` loop (slower), and generic `invokeNative` casts function pointers, which traps under Emscripten.
   - **Recommendation:** use raw natives only, and do B's spike on day one.
   - **If it fails:** the web simulator ships without `"code"` (stub), and D's tests skip there. The fallback (the browser's WebAssembly engine, fuel added by an instrumentation pass in the SDK build as a second artifact) becomes a follow-up milestone. Do not start it in parallel.
4. **Flash on the 4 MB variant.**
   - **Risk:** the image is 968,544 B now; WAMR is estimated at +150–250 kB against a 1,572,864 B slot. Storage is 896 kB, which holds only about four large modules.
   - **Recommendation:** B measures; the gate is 1.40 MB. Install checks free space; `caznic-driver` prints the module size; the guide advises < 64 kB.
5. **PSRAM.**
   - **Risk:** `MALLOC_ALWAYSINTERNAL=4096` would put small WAMR blocks in internal RAM if they went through `malloc`. The fast interpreter re-encodes code (about 2–3× the code section).
   - **Recommendation:** every allocation goes through `memAlloc(MEM_BIG)`. B measures a 192 kB module and records it. If 3 MiB does not cover 4 maximal modules plus 7 instances, B raises `kVmHeapMax` to 4 MiB through the orchestrator, because the header is frozen.
6. **Licences.**
   - WAMR: Apache-2.0 WITH LLVM-exception; keep its LICENSE in the vendored dir.
   - musl: MIT; keep COPYRIGHT.
   - compiler-rt: linked into every module under the LLVM exception; say so in `sdk/README.md`.
   - `@yowasp/clang` and LLVM licences ship in the desktop app's third-party notices.
   - The orchestrator updates the README licence line.
7. **yowasp in WKWebView** (possible JSPI or memory limits).
   - **Recommendation:** A's spike decides. If it fails, the desktop shell spawns the Node side (`caznic-driver.mjs`) as a Tauri sidecar built with Node SEA. That is a follow-up, not M23 work.
   - About 104 MB of resources enter the desktop bundle as lazy assets. Revisit download-on-first-use with integrity pinning at packaging time.
8. **Link task blocked** during `drv.check`/`drv.test`/`drv.install` of code on the device (up to a few seconds).
   - **Recommendation:** accept, as with declarative `drv.test`; the app uses a 30 s timeout.
9. **Scheduling on core 1.**
   - **Risk:** drvvm and io share priority 10 and rely on FreeRTOS time slicing (IDF default on), so a 2 s `drv_init` cannot delay the safe bytes past one tick.
   - **Recommendation:** C asserts `configUSE_TIME_SLICING` and tests the hold during a pending init. The task watchdog is not at risk: a 20 M-instruction call takes well under 5 s.
10. **Residual hold risk.** A device that treats a one-byte register write as a command can still act on a `write_read` while held. Name this in the guide; the stricter rule would kill live reads.
11. **Native back end.**
    - **Risk:** package-global symbols other than `drv_*` / `cz_alloc` must be unique project-wide (a duplicate is a link error), and globals allow only one instance.
    - **Recommendation:** validation enforces one instance; review covers the rest.
12. **Two vector runners** (A's JS reference host and C's).
    - **Risk:** they may drift.
    - **Recommendation:** §2.7 is the single definition; integration step 4 runs C's runner on A's examples.
13. **BLE upload of 192 kB** (about 256 Base64 chunks).
    - **Recommendation:** the `have` skip covers repeated tests. A true binary framing of xfer would change every transport and is out of scope. In this contract, "binary xfer" means binary-safe slots with per-consumer caps.

### Critical Files for Implementation
- /Users/thomasweiss/Dev/osh-vacuum/Firmware/CaznicOS/firmware/components/core/vm/drvvm.h (new, pinned)
- /Users/thomasweiss/Dev/osh-vacuum/Firmware/CaznicOS/sdk/include/caznic_driver.h (new, pinned)
- /Users/thomasweiss/Dev/osh-vacuum/Firmware/CaznicOS/firmware/components/core/graph/iosched.c
- /Users/thomasweiss/Dev/osh-vacuum/Firmware/CaznicOS/firmware/components/core/driver/drv_load.c
- /Users/thomasweiss/Dev/osh-vacuum/Firmware/CaznicOS/firmware/components/core/link/cmd_drv.c (with link/xfer.c)
- /Users/thomasweiss/Dev/osh-vacuum/Firmware/CaznicOS/app/src/api/commands/drivers.ts
