// fake_i2c.h – Devices on the simulated Qwiic bus: a PCA9546 multiplexer, register-file devices, scripted callbacks
// and replay devices that answer from a driver's test vector (PLAN §5.1: "the simulator replays them as a fake
// device"). fakeI2cReset installs the bus with halHostSetI2c. The replay also serves SPI and UART devices on J40
// (fake_j40.h).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"

enum { kFakeI2cDevices = 24, kFakeI2cLog = 64 };

// One transaction as the device sees it. Return ERR_OK, or ERR_NACK to not acknowledge.
typedef err_t ( *fake_dev_fn )( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );

typedef struct {
  uint8_t addr;
  int8_t  muxCh;  // channel the device sat on (-1 = main segment)
  uint8_t w[16];
  uint8_t wn;     // bytes written (only the first 16 are kept)
  uint8_t rn;     // bytes read
  bool    acked;
} fake_xfer_t;

// Removes all devices and the multiplexer, clears the log and routes the host bus here.
void fakeI2cReset( void );

// Emulates a PCA9546 at t_addr (0x70–0x77); 0 removes it.
void    fakeI2cSetMux( uint8_t t_addr );
uint8_t fakeI2cMux( void );  // its address, 0 = none

// Adds a device on the main segment (t_muxCh -1) or behind a multiplexer channel. False if the table is full.
bool fakeI2cAdd( int t_muxCh, uint8_t t_addr, fake_dev_fn t_fn, void * t_ctx );
void fakeI2cRemove( int t_muxCh, uint8_t t_addr );

// Makes a device stop answering (unplugged) or answer again.
void fakeI2cSetPresent( int t_muxCh, uint8_t t_addr, bool t_present );

// The next transaction to t_addr (the multiplexer included) fails with t_err and has no effect (a glitch).
void fakeI2cFailNext( uint8_t t_addr, err_t t_err );

// Transaction log (oldest first, the last kFakeI2cLog entries) and total count.
size_t              fakeI2cLogCount( void );
const fake_xfer_t * fakeI2cLogAt( size_t t_index );
uint32_t            fakeI2cXfers( void );
void                fakeI2cLogClear( void );

// ---------------------------------------------------------------- register-file device

// 256 byte registers with an 8-bit register pointer that auto-increments on reads and writes.
typedef struct {
  uint8_t  regs[256];
  uint8_t  ptr;
  uint32_t writes;  // register bytes written
} fake_regs_t;

err_t fakeRegsXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );

// ---------------------------------------------------------------- replay device

// Answers reads from a test vector's transcripts: the `init` lines once, then the `poll` lines in a loop. A write
// moves the cursor to the next matching write line (so retries and skipped branches resynchronise); a read returns
// the following `r` line, or zeros. Aux lines (w@0C) are served by a second replay on that address.
// The `detect` lines (what a scan's detect sequence exchanges) and the `write` lines (a device that answers writes,
// such as a Modbus board) are side scripts with their own cursors: a write found there is answered from there and
// leaves the init/poll cursor alone, so a scan before or between runs changes nothing, as with a real chip.
typedef struct {
  const cJSON * list;
  const cJSON * cur;      // next line
} fake_side_t;

typedef struct {
  const cJSON * init;
  const cJSON * poll;
  const cJSON * cur;      // next line
  bool          inPoll;
  fake_side_t   side[2];  // detect, write
  int8_t        inSide;   // the last write was a line of side[inSide]: reads come from there; -1 = init/poll
  int           aux;      // -1 = main address, else the aux address this replay serves
} fake_replay_t;

// Prepares t_out from one test vector object (borrowed; must outlive the replay) for the main address (t_aux -1)
// or one aux address.
void fakeReplayInit( fake_replay_t * t_out, const cJSON * t_vector, int t_aux );

err_t fakeReplayXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );

// The read line at the cursor ("r" or "rx"), if that is where the cursor is: its bytes (at most t_max) into t_out and
// the cursor past it. 0 when the next line is not a read.
size_t fakeReplayRead( fake_replay_t * t_r, uint8_t * t_out, size_t t_max );

// One SPI transfer (t_n bytes out of t_tx, in at t_rx) against the vector: split into the write line the vector holds
// ("w", "c", "d"; an "x" line for full duplex) and the read line after it, then served like fakeReplayXfer. Transfers
// the vector does not hold (pixel data) are taken without an answer.
err_t fakeReplaySpi( void * t_ctx, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n );
