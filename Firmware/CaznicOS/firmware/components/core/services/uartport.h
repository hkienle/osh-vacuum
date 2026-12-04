// uartport.h – The UART on J40 (proposal §2.1): open with a module's settings, which moves the debug console off the
// TXD0/RXD0 pads (the device log still reaches the app), send, receive with a timeout or up to an end byte, close.
// One user at a time: the configuration's module (resource uart:j40), else drv.test or a raw uart.xfer.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kUartMinBaud  = 1200,
  kUartMaxBaud  = 1000000,
  kUartRxMax    = 128,  // bytes one receive of a declarative driver may take
  kUartAheadMax = 256,  // bytes uartportAvailable can count (CZ_XFER_MAX)
};

typedef struct {
  uint32_t baud;      // kUartMinBaud … kUartMaxBaud
  uint8_t  dataBits;  // 7 or 8
  char     parity;    // 'N', 'E' or 'O'
  uint8_t  stopBits;  // 1 or 2
  bool     rs485;     // IO2 switches the transceiver's direction
} uartport_cfg_t;

// Creates the lock and marks the port closed. Call once before any other function.
void uartportInit( void );

// Parses a frame format such as "8N1" (data bits 7–8, parity N/E/O, stop bits 1–2). False if malformed.
bool uartportParseFormat( const char * t_s, uartport_cfg_t * t_cfg );

// Opens the port, or reconfigures it when it is open with other settings (received bytes are dropped then).
// ERR_BAD_ARGS for settings out of range, ERR_BUS if the port failed.
err_t uartportOpen( const uartport_cfg_t * t_cfg );

// Gives the pads back to the console (no effect when closed).
void uartportClose( void );
bool uartportIsOpen( void );

// Sends t_n bytes; returns once they left the wire. ERR_BUS if the port is closed or not every byte was sent.
err_t uartportWrite( const uint8_t * t_buf, size_t t_n );

// A code block's write (drv_coderun): the lock stays taken across its hold check and the write, so a hold that
// sets its flag before it takes this lock for the safe bytes is either seen by the check or sent after the write.
// The lock is recursive: the write inside takes it again.
void uartportLock( void );
void uartportUnlock( void );

// Receives into t_buf until t_n bytes arrived, or with t_until 0–255 until that byte arrived (it is stored too) or
// t_n bytes did, giving up after t_timeoutUs: ERR_TIMEOUT then. *t_got is the number of bytes stored either way.
// ERR_BUS if the port is closed. Blocks (io task, link task).
err_t uartportRead( uint8_t * t_buf, size_t t_n, int t_until, uint32_t t_timeoutUs, size_t * t_got );

// Drops bytes received but not read yet.
void uartportFlush( void );

// Bytes received and not read yet, up to kUartAheadMax (cz_uart_available). 0 when the port is closed.
size_t uartportAvailable( void );

// Microseconds one byte takes on the wire with these settings (start, data, parity and stop bits).
uint32_t uartportByteUs( const uartport_cfg_t * t_cfg );
