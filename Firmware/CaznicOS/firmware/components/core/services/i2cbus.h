// i2cbus.h – Shared access to the Qwiic bus (PLAN §3.1, §5.4): one transaction at a time, PCA9546 multiplexer
// channel selection, error counters, scan, and the bus timing (waits) used by drivers, which never include hal.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kI2cAddrMin  = 0x08,  // first address a scan probes
  kI2cAddrMax  = 0x77,  // last 7-bit address a scan probes
  kI2cMuxChans = 4,     // PCA9546
  kI2cXferMax  = 64,    // bytes per write or read of one transaction
  kI2cInaAddr  = 0x45,  // the on-board INA237 current sensor (never a driver's address)
};

// Creates the lock and resets counters. Call once before any other function.
void i2cbusInit( void );

// Bus speed (10 kHz … 1 MHz) and multiplexer address (0x70–0x77, or -1 = none) of the running configuration.
void i2cbusConfigure( uint32_t t_speedHz, int t_mux );
int  i2cbusMux( void );  // -1 when the configuration has none

// One transaction: write t_wn bytes, then (repeated START) read t_rn bytes; t_wn = t_rn = 0 probes the address.
// t_muxCh 0–3 selects a multiplexer channel first (ERR_BAD_ARGS without a multiplexer), -1 = the main segment.
// Returns ERR_OK, ERR_NACK, ERR_BUS, ERR_TIMEOUT or ERR_BAD_ARGS. Errors count towards i2cbusErrors().
err_t i2cbusXfer( int t_muxCh, uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );

// True if t_addr may never be written from outside the core: the on-board INA237 (0x45) and the multiplexer.
bool i2cbusProtected( uint8_t t_addr );

// Calls t_fn for every address that acknowledges, on the main segment and (with a multiplexer) on every channel.
// Devices on the main segment are reported once with channel -1.
void i2cbusScan( void ( *t_fn )( void * t_ctx, int t_muxCh, uint8_t t_addr ), void * t_ctx );

// Nine clocks + STOP; forgets the selected multiplexer channel.
err_t i2cbusRecover( void );
void  i2cbusLines( bool * t_sda, bool * t_scl );

// Failed transactions since boot (the `i2c_err` field of sys frames).
uint32_t i2cbusErrors( void );

// Bus timing for drivers: monotonic microseconds and a blocking wait (io task only).
uint64_t i2cbusNowUs( void );
void     i2cbusWaitUs( uint32_t t_us );
