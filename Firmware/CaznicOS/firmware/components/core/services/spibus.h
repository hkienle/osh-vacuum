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

// Code blocks (CZ_SPI_KEEP_CS), from one task only (the drvvm task): as spibusXfer; with t_keepCs the chip select
// stays low and the bus stays locked for that task until the next transfer without the flag or spibusEndKeep. t_n 0
// sends nothing.
err_t spibusXferEx( const spibus_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n, bool t_keepCs );

// Raises a chip select left low by spibusXferEx and unlocks the bus; nothing when none is low. The code host calls it
// when a drv_* function returns, so a block cannot keep the bus.
void spibusEndKeep( void );

// A code block's transfer (drv_coderun): the lock stays taken across its hold check and the transfer, so a hold that
// sets its flag before it takes this lock for the safe bytes is either seen by the check or sent after the transfer.
// The lock is recursive: the transfer inside takes it again.
void spibusLock( void );
void spibusUnlock( void );

// Frees the bus when it was used (a configuration without SPI modules is running): its pins float again, and IO2 if
// SPI drove it; an RS-485 J40 UART keeps its direction line (halSpiRelease).
void spibusRelease( void );

// Failed transactions since boot.
uint32_t spibusErrors( void );
