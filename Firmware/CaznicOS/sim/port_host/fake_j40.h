// fake_j40.h – Devices on the simulated J40 header: one SPI device per chip select (IO10, IO2) and one device on the
// J40 UART, each replaying a driver's test vector (fake_i2c.h). Transfers are logged for tests. fakeJ40Reset installs
// the bus hooks with halHostSetSpi and halHostSetUart.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fake_i2c.h"

enum { kFakeJ40Log = 64 };

typedef struct {
  bool    uart;   // a UART write, else an SPI transfer
  uint8_t cs;     // SPI: 0 = IO10, 1 = IO2
  int8_t  dc;     // SPI: D/C level, -1 = none
  uint8_t b[16];  // the first bytes sent
  size_t  n;      // bytes sent
} fake_j40_xfer_t;

// Removes the devices, clears the log and routes the host's SPI and UART here.
void fakeJ40Reset( void );

// Attaches a replay to chip select t_cs (0 = IO10, 1 = IO2) or to the UART; NULL detaches it. The replay is borrowed.
void fakeJ40SetSpi( uint8_t t_cs, fake_replay_t * t_replay );
void fakeJ40SetUart( fake_replay_t * t_replay );

// Transfer log (oldest first, the last kFakeJ40Log entries) and total count.
size_t                  fakeJ40LogCount( void );
const fake_j40_xfer_t * fakeJ40LogAt( size_t t_index );
uint32_t                fakeJ40Xfers( void );
