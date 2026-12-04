// drv_codevec.h – Test vectors of code packages (M23 contract §2.7) on either back end. Driver packages replay their
// transcripts phase by phase (detect, init, write, poll, expect, safe); code logic runs steps on a virtual clock. The
// whole run is one drv_work job (the caller blocks until it is done: link task, tools, tests).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/drv_coderun.h"
#include "driver/drv_model.h"
#include "driver/drv_vectors.h"

typedef struct {
  uint8_t         backend;            // DRV_CODE_WASM or DRV_CODE_NATIVE; DRV_CODE_NONE: the model's choice
  const uint8_t * wasm;               // wasm: the module; NULL: /drv/<id>.wasm
  size_t          wasmLen;
  code_use_t      use[VM_FN_COUNT];   // out: the maxima over all vectors (insns, import time)
  bool            ran[VM_FN_COUNT];   // out: which functions ran at least once
  uint8_t         exports;            // out: bit (1 << vm_fn_t) for every function the package has
  bool            loaded;             // out: an instance could be made at least once
  char            loadMsg[kVmMsgMax]; // out: why not (vm_result_t.msg of the first failure)
  uint8_t         loadStatus;         // out: its vm_status_t
} drv_codevec_t;

// As drvVectorsRun / drvVectorsFirstFailure; t_o may be NULL (the model's back end, the installed module).
int drvCodeVecRun( const drv_model_t * t_m, drv_codevec_t * t_o, drv_vector_result_t * t_out, int t_cap, int * t_count );
int drvCodeVecFirstFailure( const drv_model_t * t_m, drv_codevec_t * t_o, drv_vector_result_t * t_out );

// The back end a run uses when t_backend is DRV_CODE_NONE: the model's, else native when compiled in, else wasm.
uint8_t drvCodeVecBackend( const drv_model_t * t_m, uint8_t t_backend );

// Makes one instance (in a job) to learn the exports (t_o->exports); false with t_o->loadMsg when it cannot be made.
bool drvCodeVecOpen( const drv_model_t * t_m, drv_codevec_t * t_o );

// Whether the VM accepts the module (contract §2.4), in a job; false with vm_result_t.msg in t_msg.
bool drvCodeVecCheckModule( const uint8_t * t_wasm, size_t t_len, char * t_msg, size_t t_size );
