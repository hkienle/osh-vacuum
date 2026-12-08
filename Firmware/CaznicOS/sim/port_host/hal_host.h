// hal_host.h – Host implementation of hal.h on a virtual clock: board state the plant and tests can inspect and drive.
// Nothing here waits for real time; halDelayMs advances the virtual clock.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "caznic/limits.h"
#include "hal/hal.h"

// What drives J40's IO2, as the port routes it: nothing, an SPI chip select, the SPI D/C output, or the RS-485
// direction line of the J40 UART.
typedef enum { HOST_IO2_FLOAT = 0, HOST_IO2_CS, HOST_IO2_DC, HOST_IO2_DE } host_io2_t;

// Everything the core can switch or read through the HAL, as plain state.
typedef struct {
  // outputs driven by the core
  bool         rails[RAIL_COUNT];
  bool         motorEn;
  bool         brushEn;
  hal_motsig_t sigMode;
  float        pwmFreqHz;
  float        pwmDuty;
  uint32_t     uartBaud;
  char         uartParity;
  uint8_t      uartTx[512];              // bytes written to the motor UART, oldest first (stops when full)
  size_t       uartTxN;
  uint32_t     uartTxMs[64];             // halNowMs() of each write call, in order
  size_t       uartWrites;
  bool         statLed;
  uint8_t      leds[kMaxLedPixels * 3];  // GRB as written
  size_t       ledCount;
  uint32_t     ledWrites;
  uint32_t     i2cSpeed;
  uint32_t     i2cRecovers;              // halI2cRecover() calls
  uint32_t     kills;                    // halOutputsKill() calls
  // inputs read by the core (driven by the plant and by tests)
  bool         buttons[BTN_COUNT];
  bool         faultLow;
  uint8_t      uartRx[256];              // bytes waiting at the motor UART's RX (tests append; halMotorUartRead takes them)
  size_t       uartRxN;
  size_t       uartRxAt;                 // how many of them were read
  uint32_t     tacho;
  uint32_t     ntcMv;
  bool         ntcAdcOk;
  float        chipC;
  bool         i2cSdaStuck;              // a device holds SDA low: transactions fail with ERR_BUS until a recovery
  // J40 (SPI and the J40 UART)
  uint32_t       spiXfers;               // halSpiXfer calls
  uint32_t       spiReleases;            // halSpiRelease calls
  bool           spiCsKept;              // a halSpiXferEx with keepCs left the chip select low
  bool           j40UartOpen;            // halUartOpen took the J40 pads (the console is off them)
  hal_uart_cfg_t j40Uart;                // its settings
  uint32_t       j40UartOpens;           // halUartOpen calls
  uint8_t        j40Io2;                 // host_io2_t
  // system
  uint32_t     bootCounter;
  hal_wake_t   wake;
  hal_button_t wakeBtn;
  uint32_t     resetRequests;
  hal_reset_t  lastReset;
  bool         sleepRequested;
  // Bluetooth as the core set it (halBleSet)
  hal_ble_t    ble;
  char         bleName[32];
} host_board_t;

typedef err_t ( *host_i2c_fn )( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );
typedef void ( *host_link_fn )( hal_link_t t_link, const uint8_t * t_buf, size_t t_n );
// One SPI transfer on J40 as the device on t_dev->cs sees it: t_n bytes out of t_tx, t_n bytes into t_rx (NULL when
// the core ignores them; preset to FF, the level of an idle MISO).
typedef err_t ( *host_spi_fn )( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n );
// Bytes the core sent on the J40 UART; a device answers with halHostUartFeed.
typedef void ( *host_uart_fn )( const uint8_t * t_buf, size_t t_n );

// The board state (single instance).
host_board_t * halHostBoard( void );

// Power-on state: clock at 0, everything off. Unless t_coldBoot (a reset, not a power cycle) the boot counter, the
// wake cause, held buttons and the reset observations (resetRequests, lastReset) are kept.
void halHostReset( bool t_coldBoot );

// Advances the virtual clock.
void halHostAdvanceUs( uint64_t t_us );

// Lets the next t_n allocations succeed and fails every one after them (tests of out-of-memory paths); -1 = never
// fail (the default; halHostReset restores it).
void halHostFailAllocAfter( int32_t t_n );

// Routes I2C transactions (fake bus); NULL = every address NACKs.
void halHostSetI2c( host_i2c_fn t_fn );
host_i2c_fn halHostI2c( void );  // the installed bus, so a test can wrap it

// Routes SPI transfers and J40 UART bytes to fake devices; NULL = nothing attached.
void halHostSetSpi( host_spi_fn t_fn );
void halHostSetUart( host_uart_fn t_fn );

// Bytes arriving at the J40 UART's RX while it is open (dropped otherwise, and when its 1 kB buffer is full).
void halHostUartFeed( const uint8_t * t_buf, size_t t_n );

// Routes TX bytes of a link; NULL drops them. t_connected sets what halLinkConnected reports.
void halHostSetLink( hal_link_t t_link, host_link_fn t_fn, bool t_connected );

// Raises the fault line (asserted = true): calls the registered fault handler on the falling edge, like the ISR.
void halHostSetFaultLine( bool t_asserted );

// A pulse on the fault line that is over before the ISR reads the level: the handler runs with the line high again.
void halHostFaultGlitch( void );

// Silences halLog output on stderr (tests) or enables it (tool).
void halHostSetLogEcho( bool t_on );

// Root directory of the host file system; created if missing. Must be set before any halFs call.
void halHostSetFsRoot( const char * t_dir );

// Counts the stored changes (writes and removes) since start; the WebAssembly worker persists when it moves.
uint32_t halHostFsChanges( void );

// Erases the host file system, removes its directories and forgets the root (test teardown).
void halHostDropFs( void );
