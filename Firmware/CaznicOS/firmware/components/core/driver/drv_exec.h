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

// One SPI transaction or UART operation as the interpreter hands it to the bus.
typedef enum { DRV_IO_SPI = 0, DRV_IO_TX, DRV_IO_RX, DRV_IO_RX_FLUSH } drv_io_kind_t;

typedef struct {
  uint8_t         kind;       // drv_io_kind_t
  int8_t          dc;         // SPI: level of the D/C line, -1 = none
  bool            duplex;     // SPI: r receives while w goes out (rn == wn); else r follows w (zeros go out)
  const uint8_t * w;          // SPI, TX: bytes sent
  size_t          wn;
  uint8_t *       r;          // SPI: bytes received; RX: where they go
  size_t          rn;         // SPI: bytes to receive; RX: at most
  int16_t         until;      // RX: stop after this byte, -1 = after rn bytes
  uint32_t        timeoutUs;  // RX
  size_t          got;        // RX: bytes received (set by the bus, on a timeout too)
  bool            keepCs;     // SPI (code blocks): chip select stays low after the transfer (CZ_SPI_KEEP_CS)
} drv_io_t;

// Where bus operations go. The real buses go through i2cbus (with the node's multiplexer channel), spibus (with the
// driver's clock and mode and the node's chip select) and uartport; test vectors use a strict transcript. Optional
// trace hooks for drv.test.
typedef struct drv_bus {
  // I2C: one transaction (write t_wn bytes, then read t_rn bytes). t_aux is true for a declared aux address.
  err_t ( *xfer )( struct drv_bus * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                   size_t t_rn );
  // SPI and UART: one operation.
  err_t ( *io )( struct drv_bus * t_bus, drv_io_t * t_io );
  // UART (code blocks, cz_uart_available): bytes waiting; NULL = none.
  size_t ( *available )( struct drv_bus * t_bus );
  void *   ctx;
  int      muxCh;        // used by drvBusI2c
  uint32_t spiHz;        // used by drvBusSpi
  uint8_t  spiMode;
  uint8_t  spiCs;
  bool     virtualTime;  // waits advance nowUs instead of blocking (test vectors, drv.check)
  bool     held;         // an actuator held by safety (proposal §2.5) when the run starts: every op that sends fails
                         // with ERR_REFUSED; reads still run (I2C reads and write-reads whose write is at most one
                         // byte, SPI reads without write bytes, UART receive)
  bool     actuator;     // an actuator's bus (drvBusFor): unless virtualTime, a hold that begins during the run
                         // (safetyActuatorsHeld) ends it at the next transaction or wait with ERR_REFUSED
  uint64_t nowUs;        // virtual clock
  // Called after every transaction when set (drv.test with trace).
  void ( *trace )( struct drv_bus * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn,
                   const uint8_t * t_r, size_t t_rn, uint32_t t_us, err_t t_err );
  void ( *traceIo )( struct drv_bus * t_bus, const drv_io_t * t_io, uint32_t t_us, err_t t_err );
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

// The real bus of driver t_m: i2cbus with the multiplexer channel t_muxCh, spibus with chip select t_cs (0 = IO10,
// 1 = IO2), or uartport (which drvUartOpen opens). An actuator's bus watches the hold (actuator).
void drvBusFor( drv_bus_t * t_bus, const drv_model_t * t_m, int t_muxCh, uint8_t t_cs );

// Opens the J40 UART with a UART driver's settings (ERR_OK for other drivers).
err_t drvUartOpen( const drv_model_t * t_m );

// Resets vars to their initial values and outputs to invalid (NaN).
void drvInstReset( const drv_inst_t * t_inst );

// Runs sequence t_seq (drv_seq_id_t or a named sequence). A missing sequence succeeds. On failure returns the error
// (ERR_NACK, ERR_BUS, ERR_TIMEOUT, ERR_CHECK, ERR_RANGE, ERR_BUDGET; ERR_REFUSED when held) and fills t_err with
// sequence, op path, code and message. Locals start as NaN on every run.
err_t drvExecRun( const drv_inst_t * t_inst, uint16_t t_seq, drv_bus_t * t_bus, node_err_t * t_err );

// Sends the safe bytes of an actuator (proposal §2.5): each "actuator.safe" template, built from the parameters, as
// a write (I2C; SPI, with D/C low on a driver with a D/C line) or send (UART). Never held. Every template is tried
// even after a failure; returns the first error, with t_err naming sequence "safe" and the template
// ("actuator/safe/0").
err_t drvExecSafe( const drv_inst_t * t_inst, drv_bus_t * t_bus, node_err_t * t_err );

// Runtime op path of an op ("poll/4", "init/5/then/0", "seq/pixels/1") into t_out.
void drvOpPath( const drv_model_t * t_m, const drv_op_t * t_op, char * t_out, size_t t_size );
