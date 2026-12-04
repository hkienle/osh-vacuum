// caznic_driver.h – The API of CaznicOS code blocks (proposal §1.3), ABI 1. A package's sources include this header and
// the generated "cz_ports.h". The same sources build to wasm32 (installed blocks, run by WAMR) and natively (bundled,
// reviewed blocks). Frozen by the M23 contract; any change needs a new ABI number.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CZ_ABI 1

// Results of imports and of the drv_* functions: 0 (or a count) on success, a negative code on failure.
#define CZ_OK               0
#define CZ_ERR_NACK        -1   // the device did not acknowledge
#define CZ_ERR_BUS         -2   // bus error
#define CZ_ERR_TIMEOUT     -3   // no answer in time
#define CZ_ERR_REFUSED     -4   // sending is blocked while the actuator is held (§2.5), or not the block's address
#define CZ_ERR_ARGS        -5   // a length of 0 or above CZ_XFER_MAX, a bad key, a bad combination
#define CZ_ERR_CHECK       -6   // drv_*: the device is not the expected one
#define CZ_ERR_RANGE       -7   // drv_*: a value out of range
#define CZ_ERR_UNSUPPORTED -8   // an import of another bus than the block's
#define CZ_ERR_NOSPACE     -9   // the store is full
#define CZ_ERR_NOT_FOUND  -10   // no such store key

#define CZ_XFER_MAX            256    // bytes per transfer and direction
#define CZ_DELAY_MAX_US        20000  // cz_delay_us waits at most this long per call
#define CZ_UART_TIMEOUT_MAX_MS 100    // cz_uart_read waits at most this long
#define CZ_TEXT_MAX            32     // text values incl. terminator
#define CZ_LOG_MAX             96     // a cz_log line incl. terminator; longer lines are cut
#define CZ_KEY_MAX             15     // store keys: 1-15 of [a-z0-9_]
#define CZ_STORE_MAX           1024   // bytes of all stored values of one package

#define CZ_SPI_KEEP_CS 1u  // leave chip select low; it rises at the next transfer without the flag, at the latest when the drv_* function returns

#if defined( __wasm__ )
#define CZ_IMPORT( name ) __attribute__( ( import_module( "cz" ), import_name( #name ) ) )
#else
#define CZ_IMPORT( name )
#endif

// ---------------------------------------------------------------- bus: only the block's own device (I2C: its address,
// plus the manifest's i2c.aux addresses for cz_i2c_aux; SPI: its chip select; UART: the J40 UART)
CZ_IMPORT( i2c_write ) int cz_i2c_write( const uint8_t * d, size_t n );
CZ_IMPORT( i2c_read ) int cz_i2c_read( uint8_t * d, size_t n );
CZ_IMPORT( i2c_write_read ) int cz_i2c_write_read( const uint8_t * w, size_t wn, uint8_t * r, size_t rn );
CZ_IMPORT( i2c_aux ) int cz_i2c_aux( uint8_t addr, const uint8_t * w, size_t wn, uint8_t * r, size_t rn );
CZ_IMPORT( spi_transfer ) int cz_spi_transfer( const uint8_t * tx, uint8_t * rx, size_t n, uint32_t flags );
CZ_IMPORT( uart_write ) int cz_uart_write( const uint8_t * d, size_t n );
CZ_IMPORT( uart_read ) int cz_uart_read( uint8_t * d, size_t max, uint32_t timeout_ms );  // bytes received, 0 after a timeout
CZ_IMPORT( uart_available ) int cz_uart_available( void );

// ---------------------------------------------------------------- ports and parameters (indices from cz_ports.h)
CZ_IMPORT( in ) float cz_in( int p );
CZ_IMPORT( in_bool ) bool cz_in_bool( int p );
CZ_IMPORT( in_color ) uint32_t cz_in_color( int p );
CZ_IMPORT( in_valid ) bool cz_in_valid( int p );
CZ_IMPORT( out ) void cz_out( int p, float v );  // NaN or infinity: the output becomes invalid
CZ_IMPORT( out_bool ) void cz_out_bool( int p, bool b );
CZ_IMPORT( out_color ) void cz_out_color( int p, uint32_t c );
CZ_IMPORT( out_text ) void cz_out_text( int p, const char * s );  // cut to CZ_TEXT_MAX - 1 bytes
CZ_IMPORT( out_invalid ) void cz_out_invalid( int p );
CZ_IMPORT( param ) float cz_param( int i );  // num, bool 0/1, color, enum: its numeric value or option index
CZ_IMPORT( param_text ) int cz_param_text( int i, char * buf, size_t n );  // text params (an enum traps: cz_param gives its index); returns the full length

// ---------------------------------------------------------------- time and the rest
CZ_IMPORT( micros ) uint64_t cz_micros( void );
CZ_IMPORT( millis ) uint32_t cz_millis( void );
CZ_IMPORT( delay_us ) void cz_delay_us( uint32_t us );
CZ_IMPORT( armed ) bool cz_armed( void );  // false while the block's sends are blocked (§2.5)
CZ_IMPORT( log ) void cz_log( const char * msg );  // rate-limited
CZ_IMPORT( store_get ) int cz_store_get( const char * key, void * buf, size_t n );  // the value's length; copies at most n bytes
CZ_IMPORT( store_set ) int cz_store_set( const char * key, const void * buf, size_t n );

// ---------------------------------------------------------------- what the package defines
// drv_init and drv_poll are required, the rest optional. They return CZ_OK or a negative CZ_ERR_* code (any other
// negative value counts as CZ_ERR_CHECK). The host never runs two of one instance at a time.
int  drv_detect( void );  // is this the expected device? Runs before drv_init (not run by i2c_scan)
int  drv_init( void );
int  drv_poll( void );    // every period_ms
int  drv_write( void );   // inputs or live parameters changed (at most every write.min_ms)
void drv_stop( void );    // the node leaves the graph
int  drv_safe( void );    // actuators: after the host sent the safe bytes; it may send while it runs

// ---------------------------------------------------------------- SDK runtime (sdk/runtime; not imports)
int    cz_fmt( char * buf, size_t n, const char * fmt, ... ) __attribute__( ( format( printf, 3, 4 ) ) );
int    cz_vfmt( char * buf, size_t n, const char * fmt, va_list ap );
void   cz_logf( const char * fmt, ... ) __attribute__( ( format( printf, 1, 2 ) ) );
void * cz_alloc( size_t n );  // 8-byte aligned, from a fixed arena, never freed; NULL when it is used up

#ifdef __cplusplus
}
#endif
