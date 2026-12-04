// spibus.h – Shared access to the SPI bus on J40 (proposal §2): one transaction at a time with the settings of the
// device it addresses (clock, mode, chip select, D/C level), and an error counter. Drivers reach it through drv_exec
// and never include hal.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kSpiMinHz = 100000,    // slowest clock a driver may ask for
  kSpiMaxHz = 20000000,  // fastest: J40 is a pin header with flying leads, not a PCB trace
};

typedef enum { SPIBUS_CS_IO10 = 0, SPIBUS_CS_IO2, SPIBUS_CS_COUNT } spibus_cs_t;

typedef struct {
  uint32_t hz;    // kSpiMinHz … kSpiMaxHz
  uint8_t  mode;  // 0–3
  uint8_t  cs;    // spibus_cs_t
  int8_t   dc;    // level of IO2 as D/C during the transaction; -1: no D/C line
} spibus_dev_t;

// Creates the lock and resets the counter. Call once before any other function.
void spibusInit( void );

// One transaction with the chip select low: t_n bytes of t_tx out (zeros when NULL), t_n bytes in at t_rx (dropped
// when NULL). Returns ERR_OK, ERR_BAD_ARGS (settings out of range, D/C on the chip select pin), ERR_BUS or ERR_TIMEOUT;
// the last two count towards spibusErrors().
err_t spibusXfer( const spibus_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n );

// Frees the bus when it was used: its pins and IO2 float again (a configuration without SPI modules is running).
void spibusRelease( void );

// Failed transactions since boot.
uint32_t spibusErrors( void );
