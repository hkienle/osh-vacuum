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
  kVmHeapMax      = 4 * 1024 * 1024,  // PSRAM for all modules and instances together (5 modules + 7 instances, measured)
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
