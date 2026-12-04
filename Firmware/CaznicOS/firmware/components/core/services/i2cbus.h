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

enum {
  kI2cBusMinHz = 50000,    // slowest clock a configuration may set (long cables)
  kI2cBusMaxHz = 1000000,  // fastest clock (Fast-mode Plus)
  kI2cDevMinHz = 100000,   // a driver's i2c.speed is at least Standard mode, which every device supports
};

// Creates the lock and resets counters. Call once before any other function.
void i2cbusInit( void );

// Bus speed (10 kHz … 1 MHz) and multiplexer address (0x70–0x77, or -1 = none) of the running configuration.
void i2cbusConfigure( uint32_t t_speedHz, int t_mux );
int  i2cbusMux( void );  // -1 when the configuration has none

// One transaction: write t_wn bytes, then (repeated START) read t_rn bytes; t_wn = t_rn = 0 probes the address.
// t_muxCh 0–3 is a multiplexer channel (ERR_BAD_ARGS without a multiplexer), -1 = the main segment. With a
// multiplexer the segment is selected before every transaction (main segment = all channels off; a select that fails
// fails the transaction, except a NACK of the main-segment select: no multiplexer answering means no channel is on).
// Returns ERR_OK, ERR_NACK, ERR_BUS, ERR_TIMEOUT or ERR_BAD_ARGS. Errors count towards i2cbusErrors(). After ERR_BUS
// or ERR_TIMEOUT with SDA or SCL held low the bus is recovered as by i2cbusRecover() (at most once per second).
err_t i2cbusXfer( int t_muxCh, uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );

// True if t_addr may never be written from outside the core: the on-board INA237 (0x45) and the multiplexer.
bool i2cbusProtected( uint8_t t_addr );

// Calls t_fn for every address that acknowledges, on the main segment and (with a multiplexer) on every channel.
// Devices on the main segment are reported once with channel -1.
void i2cbusScan( void ( *t_fn )( void * t_ctx, int t_muxCh, uint8_t t_addr ), void * t_ctx );

// Nine clocks + STOP.
err_t i2cbusRecover( void );
void  i2cbusLines( bool * t_sda, bool * t_scl );

// Failed transactions since boot (the `i2c_err` field of sys frames) and automatic recoveries of a stuck bus.
uint32_t i2cbusErrors( void );
uint32_t i2cbusRecoveries( void );

// Bus timing for drivers: monotonic microseconds and a blocking wait (io task only).
uint64_t i2cbusNowUs( void );
void     i2cbusWaitUs( uint32_t t_us );
