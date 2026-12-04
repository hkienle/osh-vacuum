// demo_servo.c – The I2C actuator example of the SDK: one hobby servo on channel 0 of a PCA9685 at 50 Hz, the code
// counterpart of the declarative pca9685_servo driver. The host sends the safe bytes (FD 10: all outputs off) itself;
// drv_safe then puts the chip to sleep. The "fault" input provokes an endless loop (1) or a read outside memory (2)
// in wasm builds; natively both return a range error.
#include <math.h>
#include <stdint.h>

#include "caznic_driver.h"
#include "cz_ports.h"

// No fused multiply-add in the pulse arithmetic, so native builds round exactly like wasm.
#pragma STDC FP_CONTRACT OFF

enum { kMode1 = 0x00, kMode2 = 0x01, kSubAddr1 = 0x02, kAllCall = 0x05, kLed0 = 0x06, kPrescale = 0xFE };

static int readReg( uint8_t t_reg, uint8_t * t_v ) { return cz_i2c_write_read( &t_reg, 1, t_v, 1 ); }

static int writeReg( uint8_t t_reg, uint8_t t_v ) {

  uint8_t b[2] = { t_reg, t_v };
  return cz_i2c_write( b, sizeof b );
}

int drv_detect( void ) {

  uint8_t a, b;
  int     rc = readReg( kSubAddr1, &a );
  if ( rc < 0 ) return rc;
  rc = readReg( kAllCall, &b );
  if ( rc < 0 ) return rc;
  // Power-on values of SUBADR1 and ALLCALLADR.
  return 0xE2 == a && 0xE0 == b ? CZ_OK : CZ_ERR_CHECK;
}

int drv_init( void ) {

  int rc;
  if ( ( rc = writeReg( kMode1, 0x10 ) ) < 0 ) return rc;     // sleep: the prescaler only takes a value then
  if ( ( rc = writeReg( kPrescale, 0x79 ) ) < 0 ) return rc;  // 25 MHz / (4096 × 50 Hz) - 1
  if ( ( rc = writeReg( kMode1, 0x20 ) ) < 0 ) return rc;     // wake up, register auto-increment
  cz_delay_us( 1000 );                                        // the oscillator needs 500 µs
  return writeReg( kMode2, 0x04 );                            // totem-pole outputs
}

static int fault( void ) {

  int f = (int)cz_in( CZ_IN_FAULT );
#ifdef __wasm__
  if ( 1 == f ) {

    for ( ;; ) {
    }
  }
  if ( 2 == f ) {

    return *(volatile int32_t *)0x30000;  // beyond the 128 kB of linear memory: a trap
  }
  return CZ_OK;
#else
  return 1 == f || 2 == f ? CZ_ERR_RANGE : CZ_OK;
#endif
}

int drv_write( void ) {

  int rc = fault();
  if ( rc ) {

    return rc;
  }
  float lo    = cz_param( CZ_PARAM_MIN_MS );
  float hi    = cz_param( CZ_PARAM_MAX_MS );
  float angle = cz_in( CZ_IN_ANGLE );
  angle       = angle < 0 ? 0 : angle > 180 ? 180 : angle;
  // 4096 steps per 20 ms period: 204.8 steps per millisecond.
  float    ms = lo + angle / 180.0f * ( hi - lo );
  uint32_t p  = (uint32_t)roundf( ms * 204.8f );
  uint8_t  b[5] = { kLed0, 0x00, 0x00, (uint8_t)( p & 0xFF ), (uint8_t)( p >> 8 ) };
  return cz_i2c_write( b, sizeof b );
}

int drv_poll( void ) {

  uint8_t mode1;
  int     rc = readReg( kMode1, &mode1 );
  if ( rc < 0 ) return rc;
  cz_out( CZ_OUT_MODE1, mode1 );
  return CZ_OK;
}

void drv_stop( void ) { writeReg( kMode1, 0x10 ); }

int drv_safe( void ) { return writeReg( kMode1, 0x10 ); }
