// drv_coderun.h – One running code package (M23 contract §2.5): the host callbacks both back ends call (bus, ports,
// parameters, log, store, clock), the module cache, and the mapping of results to node errors. Used by the node
// adapter (drv_code), the vector runner (drv_codevec) and drv.test. A code_run_t is self-contained: it copies what it
// needs from the model at setup, so a job may outlive the catalog entry it came from.
//
// Threading: every function but codeRunSetup and codeRunParams runs inside a drv_work job (drvvm task on the device).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/codec.h"
#include "caznic/limits.h"
#include "driver/drv_exec.h"
#include "driver/drv_model.h"
#include "driver/drv_native.h"
#include "graph/node.h"
#include "services/kvstore.h"
#include "vm/drvvm.h"

enum {
  kCodeLogMax    = 96,      // CZ_LOG_MAX: a log line incl. terminator
  kCodeLogBurst  = 5,       // lines at once …
  kCodeLogEvery  = 200000,  // … then one per 200 ms (5 per second)
  kCodeDelayMax  = 20000,   // CZ_DELAY_MAX_US
  kCodeUartMaxMs = 100,     // CZ_UART_TIMEOUT_MAX_MS
  kCodeXferMax   = 256,     // CZ_XFER_MAX
};

typedef struct {
  bool     valid;  // set by the package (invalid until the first cz_out*)
  float    num;    // num, bool 0/1, color as a number
  uint32_t bits;   // bool 0/1, color 0xRRGGBB
} code_out_t;

typedef struct {
  uint32_t insns;
  uint32_t hostUs;
} code_use_t;

typedef struct code_mod code_mod_t;
typedef struct code_run code_run_t;

struct code_run {
  // what runs (codeRunSetup copies it from the model)
  char          id[kDrvIdMax + 1];
  char          node[kIdMax + 1];       // for log lines ("" outside a graph)
  char          sha256[kSha256Hex + 1];
  uint8_t       backend;                // drv_backend_t
  uint8_t       bus;                    // drv_bus_kind_t
  uint8_t       addr;
  int8_t        muxCh;
  uint8_t       aux[kDrvMaxAux];
  uint8_t       auxCount;
  uint32_t      spiHz;
  uint8_t       spiMode;
  uint8_t       spiCs;
  uint8_t       inCount, outCount, paramCount;
  uint8_t       outType[kDrvMaxPorts];  // val_type_t
  uint8_t       paramType[kDrvMaxParams];
  // what the calls see: snapshots taken when a job is posted
  vm_in_t       in[kDrvMaxPorts];
  float         paramNum[kDrvMaxParams];
  char          paramText[kDrvMaxParams][kTextMax];
  // outputs as the package set them; they keep their value between calls
  code_out_t    out[kDrvMaxPorts];
  char          outText[kDrvMaxPorts][kTextMax];
  // the bus: the real one (codeRunSetup binds it), or a transcript or traced bus set by the owner
  drv_bus_t *   via;
  drv_bus_t     real;
  bool          actuator;
  volatile bool held;     // an actuator held by safety (§2.5 hold table); set by the io task at any time
  // log: a token bucket, and an optional sink (drv.test)
  void ( *logSink )( code_run_t * t_r, const char * t_line );
  void *        logCtx;
  uint64_t      logAtUs;  // when the bucket was last refilled
  uint8_t       logTokens;
  uint32_t      logDropped;
  kv_store_t *  store;    // opened and closed by the owner; NULL: get finds nothing, set has no space
  // the instance
  code_mod_t *               mod;
  vm_inst_t *                vm;
  const drv_native_pkg_t *   pkg;
  drv_native_inst_t *        nat;
  uint8_t                    curFn;  // vm_fn_t of the call running now, VM_FN_COUNT between calls
  bool                       keptCs;
  bool                       alive;  // an instance exists and none of its calls trapped or ran out of budget
};

// Copies the package's identity, ports, parameter types and bus binding (I2C address and multiplexer channel, SPI chip
// select 0 = IO10 / 1 = IO2) into t_r; inputs at their defaults and valid, outputs invalid, no instance.
void codeRunSetup( code_run_t * t_r, const drv_model_t * t_m, uint8_t t_addr, int8_t t_muxCh, uint8_t t_cs );

// The package's own parameters (the first t_r->paramCount of t_vals): numbers, and the text of text parameters.
void codeRunParams( code_run_t * t_r, const param_val_t * t_vals );

// What cz_in, cz_in_bool and cz_in_color see of an input value (bool 0/1, color 0xRRGGBB, numbers as they are).
vm_in_t codeRunIn( float t_num, bool t_valid );

// A new instance (a running one is freed first, without drv_stop). Wasm: the module from t_wasm, or when NULL from
// /drv/<id>.wasm with its SHA-256 checked, shared through the module cache. Native: the compiled-in package.
// Returns t_res->status (VM_OK, VM_INVALID, VM_NO_MEMORY, VM_UNAVAILABLE).
vm_status_t codeRunOpen( code_run_t * t_r, const uint8_t * t_wasm, size_t t_len, vm_result_t * t_res );

bool codeRunHas( const code_run_t * t_r, vm_fn_t t_fn );

// Calls t_fn (it must exist) and ends a chip select left low; afterwards t_r->alive says whether the instance lives on.
vm_status_t codeRunCall( code_run_t * t_r, vm_fn_t t_fn, vm_result_t * t_res );

// Frees the instance and releases its module (the store stays open).
void codeRunClose( code_run_t * t_r );

// The node error of a call's result (§2.5 table); t_err may be NULL. seq "init", op "drv_init".
err_t codeRunResult( vm_fn_t t_fn, const vm_result_t * t_res, node_err_t * t_err );

// The clock the package sees (the bus's virtual clock in vector runs).
uint64_t codeRunNowUs( const code_run_t * t_r );

// Module cache: modules in RAM (tests), and freeing them all (instances must be gone; before vmShutdown).
int  codeModCount( void );
void codeModReset( void );
