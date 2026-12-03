// drv_exec.h – Op interpreter (PLAN §5.4 "Execute"): runs one sequence of a loaded driver over an explicit frame
// stack (no recursion, no allocation) against a bus abstraction, so the same code serves real devices, test vectors
// and traced test runs.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "driver/drv_model.h"
#include "graph/node.h"

// Where bus operations go. The real bus goes through i2cbus with the node's multiplexer channel; test vectors use a
// strict transcript. Optional trace hook for drv.test.
typedef struct drv_bus {
  // One transaction (write t_wn bytes, then read t_rn bytes). t_aux is true for a declared aux address.
  err_t ( *xfer )( struct drv_bus * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                   size_t t_rn );
  void *   ctx;
  int      muxCh;        // used by drvBusI2c
  bool     virtualTime;  // waits advance nowUs instead of blocking (test vectors, drv.check)
  uint64_t nowUs;        // virtual clock
  // Called after every transaction when set (drv.test with trace).
  void ( *trace )( struct drv_bus * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn,
                   const uint8_t * t_r, size_t t_rn, uint32_t t_us, err_t t_err );
  void *   traceCtx;
} drv_bus_t;

// The memory one running instance of a driver works on (see drv_node for where it lives).
typedef struct {
  const drv_model_t * m;
  double *            nums;     // m->slotCount number slots: params, inputs, outputs, vars, locals
  uint8_t *           bufs;     // m->bufBytes
  uint16_t *          bufLens;  // m->bufCount: valid bytes of each buffer (last read)
  uint8_t *           fb;       // display framebuffer (width × height / 8) or NULL
  uint8_t             addr;     // the node's I2C address
} drv_inst_t;

// A bus on i2cbus: transactions to the given multiplexer channel, real waits.
void drvBusI2c( drv_bus_t * t_bus, int t_muxCh );

// Resets vars to their initial values and outputs to invalid (NaN).
void drvInstReset( const drv_inst_t * t_inst );

// Runs sequence t_seq (drv_seq_id_t or a named sequence). A missing sequence succeeds. On failure returns the error
// (ERR_NACK, ERR_BUS, ERR_TIMEOUT, ERR_CHECK, ERR_RANGE, ERR_BUDGET) and fills t_err with sequence, op path, code and
// message. Locals start as NaN on every run.
err_t drvExecRun( const drv_inst_t * t_inst, uint16_t t_seq, drv_bus_t * t_bus, node_err_t * t_err );

// Runtime op path of an op ("poll/4", "init/5/then/0", "seq/pixels/1") into t_out.
void drvOpPath( const drv_model_t * t_m, const drv_op_t * t_op, char * t_out, size_t t_size );
