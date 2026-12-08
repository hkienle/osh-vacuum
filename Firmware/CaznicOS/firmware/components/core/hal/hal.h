// hal.h – The only interface between the portable core and a platform (PLAN §3.3).
// Semantic board functions, no pin numbers. Implemented by port_esp32 (device) and sim/port_host (host, WASM).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

// ---------------------------------------------------------------- time and synchronisation
uint32_t halNowMs( void );                 // monotonic milliseconds since boot
uint64_t halNowUs( void );                 // monotonic microseconds since boot
void     halDelayMs( uint32_t t_ms );      // blocks the calling task (host: advances the virtual clock)
void     halDelayUs( uint32_t t_us );      // short busy wait (host: advances the virtual clock)

typedef void * hal_mutex_t;
hal_mutex_t halMutexCreate( void );        // NULL on failure; the host build may return a dummy handle
void        halMutexLock( hal_mutex_t t_m );
void        halMutexUnlock( hal_mutex_t t_m );
void        halCriticalEnter( void );      // short section shared with other tasks (never with ISRs doing I/O)
void        halCriticalExit( void );

// ---------------------------------------------------------------- memory (PLAN §3.5)
// Allocations happen in the boot, link and drvvm tasks only (never in a tick, the io task's hooks or an ISR).
enum { HAL_MEM_FAST = 1, HAL_MEM_BIG = 2 };  // internal RAM vs. PSRAM; the host maps both to malloc
void * halMemAlloc( size_t t_size, uint32_t t_caps );
void   halMemFree( void * t_ptr );

// ---------------------------------------------------------------- power rails
typedef enum { RAIL_3V3_EXT = 0, RAIL_5V_EXT, RAIL_COUNT } hal_rail_t;
void halRailSet( hal_rail_t t_rail, bool t_on );
bool halRailGet( hal_rail_t t_rail );

// ---------------------------------------------------------------- power outputs
void halMotorEnable( bool t_on );   // MOT_EN (IO42): battery to J20 and V_MOT
void halBrushEnable( bool t_on );   // BRUSH_EN (IO45)
void halOutputsKill( void );        // ISR-safe: MOT_EN and BRUSH_EN low immediately

// ---------------------------------------------------------------- fault line PWR_FLT_N (IO39)
// t_low: the line's level when the interrupt ran. False means the pulse had already ended (a glitch shorter than the
// interrupt latency, a few microseconds); a real fault holds the line low until its source is switched off.
typedef void ( *hal_fault_fn )( bool t_low );
bool halFaultLineLow( void );                        // true while the line is asserted
void halFaultSetHandler( hal_fault_fn t_handler );   // called from ISR context after halOutputsKill()

// ---------------------------------------------------------------- motor signal J61 (IO17 TX/PWM, IO18 RX)
typedef enum { MOTSIG_OFF = 0, MOTSIG_PWM, MOTSIG_UART } hal_motsig_t;
void   halMotorSigMode( hal_motsig_t t_mode );
void   halMotorPwm( float t_freqHz, float t_duty01 );              // duty 0..1, not inverted by the HAL
void   halMotorUartConfig( uint32_t t_baud, char t_parity );       // parity 'N', 'E' or 'O'; RX inverted inside
size_t halMotorUartWrite( const uint8_t * t_buf, size_t t_n );
size_t halMotorUartRead( uint8_t * t_buf, size_t t_max );

// ---------------------------------------------------------------- tacho J61 pin 4 (IO16)
uint32_t halTachoCount( void );  // monotonic count of tacho pulses

// ---------------------------------------------------------------- buttons
typedef enum { BTN_TRIG = 0, BTN_PLUS, BTN_MINUS, BTN_BOOT, BTN_COUNT } hal_button_t;
bool halButtonRaw( hal_button_t t_btn );  // true while pressed (electrical level, not debounced)

// ---------------------------------------------------------------- status LED and LED strip
void halStatLed( bool t_on );
void halLedsWrite( const uint8_t * t_grb, size_t t_count );  // t_count pixels, 3 bytes each in GRB order

// ---------------------------------------------------------------- analog
bool halNtcMillivolts( uint32_t * t_mv );  // NTC divider at IO4, false if the ADC read failed
bool halChipTempC( float * t_c );          // ESP32 internal temperature sensor

// ---------------------------------------------------------------- I2C (IO8 SDA, IO9 SCL)
// One transaction: write t_wn bytes, then (repeated START) read t_rn bytes. t_wn = t_rn = 0 probes the address.
// Returns ERR_OK, ERR_NACK, ERR_BUS or ERR_TIMEOUT.
err_t halI2cXfer( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );
void  halI2cSetSpeed( uint32_t t_hz );
err_t halI2cRecover( void );                       // nine clocks + STOP
void  halI2cLineLevels( bool * t_sda, bool * t_scl );

// ---------------------------------------------------------------- SPI on J40 (IO12 SCK, IO11 MOSI, IO13 MISO)
// Chip select IO10 or IO2; IO2 may instead be a display's D/C line. 3V3_EXT need not be on (J40 is plain 3.3 V logic).
typedef enum { HAL_SPI_CS_IO10 = 0, HAL_SPI_CS_IO2, HAL_SPI_CS_COUNT } hal_spi_cs_t;
typedef struct {
  uint32_t hz;    // clock, 100 kHz – 40 MHz (rounded down to what the peripheral can make)
  uint8_t  mode;  // 0–3: CPOL << 1 | CPHA
  uint8_t  cs;    // hal_spi_cs_t
  int8_t   dc;    // level of IO2 as D/C during the transaction; -1: IO2 is not a D/C line
} hal_spi_dev_t;
// One transaction with CS low: clocks out t_n bytes of t_tx (zeros when NULL) and stores the t_n bytes clocked in at
// t_rx (dropped when NULL). Any length; the port splits it for DMA. Returns ERR_OK, ERR_BUS or ERR_TIMEOUT.
err_t halSpiXfer( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n );
// The same; with t_keepCs the chip select stays low after the transfer (code blocks, CZ_SPI_KEEP_CS) until the next
// transfer without it, or halSpiRelease.
err_t halSpiXferEx( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n, bool t_keepCs );
// Frees the bus; its pins float again (MISO pulled up: an empty bus reads FF). IO2 too, if SPI drove it (chip select
// or D/C) and it is not the direction line of an open RS-485 J40 UART.
void  halSpiRelease( void );

// ---------------------------------------------------------------- UART on J40 (TXD0 / RXD0 pads, IO2 RS-485 DE)
// Opening routes the pads from the debug console (UART0) to this UART; closing gives them back. The device log
// still reaches the app over the link.
typedef struct {
  uint32_t baud;      // 300 – 1 000 000
  uint8_t  dataBits;  // 7 or 8
  char     parity;    // 'N', 'E' or 'O'
  uint8_t  stopBits;  // 1 or 2
  bool     rs485;     // IO2 drives the transceiver's DE / RE (high while sending)
} hal_uart_cfg_t;
err_t  halUartOpen( const hal_uart_cfg_t * t_cfg );     // reconfigures when already open; ERR_BUS on failure
void   halUartClose( void );
size_t halUartWrite( const uint8_t * t_buf, size_t t_n );  // returns once the bytes are sent (bounded wait)
size_t halUartRead( uint8_t * t_buf, size_t t_max );       // never blocks
void   halUartFlushRx( void );                              // drops received bytes not read yet

// ---------------------------------------------------------------- files (LittleFS on the device)
typedef void ( *hal_fs_list_fn )( void * t_ctx, const char * t_name, size_t t_size );
err_t halFsRead( const char * t_path, void * t_buf, size_t t_max, size_t * t_n );   // ERR_NOT_FOUND, ERR_TOO_LARGE
err_t halFsWrite( const char * t_path, const void * t_buf, size_t t_n );           // atomic: temp file + rename
err_t halFsRemove( const char * t_path );
err_t halFsList( const char * t_dir, hal_fs_list_fn t_fn, void * t_ctx );           // file names without directory
err_t halFsFree( size_t * t_total, size_t * t_used );
err_t halFsFormat( void );                                                          // factory reset: erase storage

// ---------------------------------------------------------------- link transports
// RX bytes are pushed by the port with linkRxBytes() (caznic/core.h).
typedef enum { LINK_USB = 0, LINK_BLE, LINK_COUNT } hal_link_t;
size_t halLinkWrite( hal_link_t t_link, const uint8_t * t_buf, size_t t_n );  // bytes accepted, never blocks
bool   halLinkConnected( hal_link_t t_link );

// Bluetooth visibility (settings ble.mode, PLAN Q4). OFF: not advertising, a connection is ended. HIDDEN: not
// advertising, a connection stays. VISIBLE: advertising while nobody is connected. t_name is the advertised and GAP
// device name. Link task only; cheap when nothing changed.
typedef enum { HAL_BLE_OFF = 0, HAL_BLE_HIDDEN, HAL_BLE_VISIBLE } hal_ble_t;
void halBleSet( const char * t_name, hal_ble_t t_state );

// ---------------------------------------------------------------- system
typedef enum { HAL_RESET_NORMAL = 0, HAL_RESET_BOOTLOADER, HAL_RESET_SAFE } hal_reset_t;
typedef enum { HAL_WAKE_POWER_ON = 0, HAL_WAKE_BUTTON, HAL_WAKE_OTHER } hal_wake_t;
typedef enum { HAL_LOG_ERROR = 0, HAL_LOG_WARN, HAL_LOG_INFO, HAL_LOG_DEBUG } hal_log_level_t;

typedef struct {
  char     model[16];        // "esp32s3", "host"
  char     mac[18];          // "AA:BB:CC:DD:EE:FF"
  char     resetReason[16];  // "power_on", "software", "panic", "watchdog", "deep_sleep", …
  uint32_t flashBytes;
  uint32_t psramBytes;
  uint32_t cpuMhz;
} hal_chip_info_t;

void       halReset( hal_reset_t t_mode );                // does not return on the device
void       halSleep( void );                              // deep sleep, wake on TRIG / PLUS / MINUS
hal_wake_t halWakeCause( hal_button_t * t_btn );          // t_btn receives the wake button for HAL_WAKE_BUTTON
void       halChipInfo( hal_chip_info_t * t_info );
uint32_t   halBootCounterGet( void );                     // survives a reset (RTC memory), 0 after power-on
void       halBootCounterSet( uint32_t t_value );
void       halLog( hal_log_level_t t_level, const char * t_text );
