// icm20948_fusion.c – TDK ICM-20948 with sensor fusion (proposal §1.5, §1.9): the accelerometer and gyroscope over
// I2C and the AK09916 magnetometer inside the package (aux address 0x0C, reached through the chip's bypass mux), fused
// by a Madgwick filter into roll, pitch and a compass heading. It is used instead of the declarative icm20948 driver,
// which takes pitch and roll from gravity alone; both claim the same addresses.
//
// Frames. The body frame is the accelerometer's: Z points up when the board lies flat. The AK09916's Y and Z axes
// point the other way, so they are turned round when read. The earth frame is north, west, up (Madgwick's: magnetic
// north along X, gravity along -Z). The quaternion s_q turns body vectors into earth vectors. Heading is the angle
// from magnetic north to the body's X axis, clockwise seen from above.
//
// Fusion. The first sample sets the orientation directly (roll and pitch from gravity, heading from the tilt-corrected
// compass), so the outputs are right at once instead of converging over seconds. Every later sample integrates the
// gyroscope over the real time since the previous one, corrects roll and pitch by a fixed step of beta towards
// gravity (Madgwick's step) and, while the compass has a fresh reading, turns the heading alone towards magnetic north
// (9-DOF; else 6-DOF, and the heading follows the gyroscope). The compass never tilts the estimate: its vertical part is
// larger than its level part (central Europe: 44 µT against 20 µT), so in Madgwick's joint step a disturbed reading
// turned roll and pitch further than the heading.
//
// Gyroscope offset. Whenever the board lies still for a second, the mean rate is the gyroscope's offset; it is
// subtracted from then on and kept in the store, so the next start begins with it.
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "caznic_driver.h"
#include "cz_ports.h"

// No fused multiply-add, so the native host build rounds like the wasm module. GCC (the device) ignores the pragma and
// may fuse: a few ulps, far below what the filter resolves.
#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

// ICM-20948 registers: bank 0 unless noted. REG_BANK_SEL is at 0x7F in every bank.
enum {
  kRegBankSel   = 0x7F,
  kRegWhoAmI    = 0x00,
  kRegUserCtrl  = 0x03,
  kRegPwrMgmt1  = 0x06,
  kRegPwrMgmt2  = 0x07,
  kRegIntPinCfg = 0x0F,
  kRegSensors   = 0x2D,  // accel X Y Z, gyro X Y Z, temperature: 14 bytes, big-endian
  kRegGyroCfg1  = 0x01,  // bank 2
  kRegAccelCfg  = 0x14,  // bank 2
};

enum {
  kWhoAmI     = 0xEA,
  kPwrReset   = 0x80,
  kPwrSleep   = 0x40,
  kPwrClkAuto = 0x01,  // the gyroscope's PLL once it runs, else the internal oscillator
  kBypassEn   = 0x02,  // INT_PIN_CFG: the auxiliary bus (the magnetometer) joins the main bus
  kLowPass    = 4 << 3 | 1,  // DLPFCFG 4 and FCHOICE: about 24 Hz on both, below the poll's 50 Hz Nyquist frequency
};

// AK09916 at aux address 0x0C.
enum {
  kMagAddr    = 0x0C,
  kMagWia1    = 0x00,  // 0x48 (AKM), then WIA2: 0x09 (AK09916)
  kMagSt1     = 0x10,  // ST1, X Y Z little-endian, TMPS, ST2: 9 bytes; reading ST2 releases the next sample
  kMagCntl2   = 0x31,
  kMagDrdy    = 0x01,  // ST1: a new sample
  kMagHofl    = 0x08,  // ST2: magnetic overflow, the sample is wrong
  kMagOff     = 0x00,
  kMagCont100 = 0x08,  // continuous measurement at 100 Hz, as fast as the poll
};

static const float    kGyroLsb[4]  = { 131.0f, 65.5f, 32.8f, 16.4f };  // LSB per °/s at ±250 … ±2000 °/s
static const float    kMagUt       = 0.15f;                          // µT per LSB
static const float    kDeg         = 57.29577951f;                   // degrees per radian
static const uint64_t kMagMaxAgeUs = 100000;  // an older compass reading no longer steers the heading
static const float    kDtMaxS      = 0.1f;    // a longer gap (or none on the clock) counts as one period
static const float    kGradMin     = 1e-5f;   // the readings already agree with the estimate: no correction step
// Still: every sample of a window within 1 ± 0.1 g, every rate within the chip's offset tolerance (±5 °/s) and
// changing by less than 1 °/s across the window (noise is about 0.1 °/s rms at the 24 Hz low-pass).
static const float    kStillG      = 0.1f;
static const float    kStillRate   = 5.0f;
static const float    kStillSpread = 1.0f;
static const int      kStillN      = 100;            // samples: a second at the 10 ms poll
static const float    kOffsetMoved = 0.1f;           // °/s an offset must move before it is stored again …
static const uint64_t kOffsetGapUs = 600000000;      // … and at most every 10 minutes: the store lives in flash
static const char     kOffsetKey[] = "gyro_offset";  // float[3], °/s

static float    s_q[4];          // w x y z, body to earth
static float    s_beta;          // correction step, rad/s
static float    s_accelLsb;      // LSB per g
static float    s_gyroLsb;       // LSB per °/s
static float    s_magOffset[3];  // hard iron, body frame, µT
static float    s_mag[3];        // latest compass reading, body frame, µT, offsets removed
static bool     s_magValid;
static bool     s_magFailed;  // the last compass read failed (logged once)
static uint64_t s_magUs;      // time of s_mag
static uint64_t s_lastUs;     // time of the last sample fused
static bool     s_aligned;    // s_q was set from a sample
static bool     s_headingSet;  // … and its heading from the compass
static float    s_offset[3];      // gyroscope offset, °/s
static float    s_offsetKept[3];  // … as the store holds it
static bool     s_offsetIsKept;   // the store holds one
static bool     s_offsetWritten;  // this start wrote it, at s_offsetUs
static uint64_t s_offsetUs;
static int      s_stillN;  // samples of the still window so far, with their sum and range per axis
static float    s_stillSum[3], s_stillMin[3], s_stillMax[3];

// ---------------------------------------------------------------- bus

static int writeReg( uint8_t t_reg, uint8_t t_v ) {

  uint8_t b[2] = { t_reg, t_v };
  return cz_i2c_write( b, sizeof b );
}

static int readRegs( uint8_t t_reg, uint8_t * t_d, size_t t_n ) { return cz_i2c_write_read( &t_reg, 1, t_d, t_n ); }

static int bank( uint8_t t_bank ) { return writeReg( kRegBankSel, (uint8_t)( t_bank << 4 ) ); }

static int writeMag( uint8_t t_reg, uint8_t t_v ) {

  uint8_t b[2] = { t_reg, t_v };
  return cz_i2c_aux( kMagAddr, b, sizeof b, NULL, 0 );
}

static int readMag( uint8_t t_reg, uint8_t * t_d, size_t t_n ) { return cz_i2c_aux( kMagAddr, &t_reg, 1, t_d, t_n ); }

static float be16( const uint8_t * t_d ) { return (float)(int16_t)( (uint16_t)( t_d[0] << 8 ) | t_d[1] ); }

static float le16( const uint8_t * t_d ) { return (float)(int16_t)( (uint16_t)( t_d[1] << 8 ) | t_d[0] ); }

// ---------------------------------------------------------------- fusion

static float invNorm( const float * t_v, int t_n ) {

  float s = 0.0f;
  for ( int k = 0; k < t_n; ++k ) {

    s += t_v[k] * t_v[k];
  }
  return s > 0.0f ? 1.0f / sqrtf( s ) : 0.0f;
}

// Sets the orientation from one sample: roll and pitch from gravity, the heading from the compass turned level (0
// without it).
static void align( const float t_a[3], const float * t_m ) {

  float roll  = atan2f( t_a[1], t_a[2] );
  float pitch = atan2f( -t_a[0], sqrtf( t_a[1] * t_a[1] + t_a[2] * t_a[2] ) );
  float yaw   = 0.0f;
  if ( t_m ) {

    float cr = cosf( roll ), sr = sinf( roll ), cp = cosf( pitch ), sp = sinf( pitch );
    float hx = cp * t_m[0] + sp * ( sr * t_m[1] + cr * t_m[2] );
    float hy = cr * t_m[1] - sr * t_m[2];
    yaw      = -atan2f( hy, hx );  // turns the level field onto north (+X)
  }
  float cr = cosf( 0.5f * roll ), sr = sinf( 0.5f * roll );
  float cp = cosf( 0.5f * pitch ), sp = sinf( 0.5f * pitch );
  float cy = cosf( 0.5f * yaw ), sy = sinf( 0.5f * yaw );
  s_q[0]       = cr * cp * cy + sr * sp * sy;
  s_q[1]       = sr * cp * cy - cr * sp * sy;
  s_q[2]       = cr * sp * cy + sr * cp * sy;
  s_q[3]       = cr * cp * sy - sr * sp * cy;
  s_aligned    = true;
  s_headingSet = NULL != t_m;
}

// Adds t_k times t_d to s_q and makes it a unit quaternion again.
static void advance( const float t_d[4], float t_k ) {

  for ( int k = 0; k < 4; ++k ) {

    s_q[k] += t_d[k] * t_k;
  }
  float qn = invNorm( s_q, 4 );
  for ( int k = 0; k < 4; ++k ) {

    s_q[k] *= qn;
  }
}

// Turns the estimate by t_angle (radians, counter-clockwise seen from above) about the earth's vertical axis: only the
// heading changes.
static void turnHeading( float t_angle ) {

  float c = cosf( 0.5f * t_angle ), sz = sinf( 0.5f * t_angle );
  float w = s_q[0], x = s_q[1], y = s_q[2], z = s_q[3];
  s_q[0]   = c * w - sz * z;
  s_q[1]   = c * x - sz * y;
  s_q[2]   = c * y + sz * x;
  s_q[3]   = c * z + sz * w;
  float qn = invNorm( s_q, 4 );
  for ( int k = 0; k < 4; ++k ) {

    s_q[k] *= qn;
  }
}

// One step. Predict: turn the estimate by the gyroscope's rate (rad/s) over dt. Correct the tilt with Madgwick's
// gravity step: a fixed step of beta * dt down the normalised gradient of the error between measured gravity and the
// direction the estimate expects. That error does not change when the estimate turns about the vertical, so the step
// leaves the heading alone. Both corrections look at the predicted estimate: against the one before the turn, they
// would push it one sample's rotation ahead whenever the sensor turns. Then the compass turns the heading.
static void fuse( const float t_g[3], const float t_a[3], const float * t_m, float t_dt ) {

  float w = s_q[0], x = s_q[1], y = s_q[2], z = s_q[3];
  float d[4] = {
    0.5f * ( -x * t_g[0] - y * t_g[1] - z * t_g[2] ),
    0.5f * ( w * t_g[0] + y * t_g[2] - z * t_g[1] ),
    0.5f * ( w * t_g[1] - x * t_g[2] + z * t_g[0] ),
    0.5f * ( w * t_g[2] + x * t_g[1] - y * t_g[0] ),
  };
  advance( d, t_dt );
  float an = invNorm( t_a, 3 );
  if ( an > 0.0f ) {  // free fall gives no direction

    w = s_q[0], x = s_q[1], y = s_q[2], z = s_q[3];
    float ax = t_a[0] * an, ay = t_a[1] * an, az = t_a[2] * an;
    // Gravity as the estimate expects it (the third row of the rotation) minus the measurement, and J^T f.
    float f0   = 2.0f * ( x * z - w * y ) - ax;
    float f1   = 2.0f * ( w * x + y * z ) - ay;
    float f2   = 1.0f - 2.0f * ( x * x + y * y ) - az;
    float s[4] = {
      -2.0f * y * f0 + 2.0f * x * f1,
      2.0f * z * f0 + 2.0f * w * f1 - 4.0f * x * f2,
      -2.0f * w * f0 + 2.0f * z * f1 - 4.0f * y * f2,
      2.0f * x * f0 + 2.0f * y * f1,
    };
    // The step has a fixed size: below float noise its direction would be noise too, so it is left out.
    float sn = invNorm( s, 4 );
    if ( sn > 0.0f && 1.0f / sn > kGradMin ) {

      advance( s, -s_beta * sn * t_dt );
    }
  }
  if ( t_m ) {

    // The compass reading in the earth frame: the estimate takes the tilt out. Its level part should point north
    // (+X); the angle by which it misses is turned out about the vertical, by at most 2 beta dt per sample (the turn
    // a Madgwick step of beta dt makes, so the heading is pulled back as fast as before) and never past the reading.
    w = s_q[0], x = s_q[1], y = s_q[2], z = s_q[3];
    float hx = ( 1.0f - 2.0f * ( y * y + z * z ) ) * t_m[0] + 2.0f * ( x * y - w * z ) * t_m[1] +
               2.0f * ( x * z + w * y ) * t_m[2];
    float hy = 2.0f * ( x * y + w * z ) * t_m[0] + ( 1.0f - 2.0f * ( x * x + z * z ) ) * t_m[1] +
               2.0f * ( y * z - w * x ) * t_m[2];
    float off  = atan2f( hy, hx );  // north lies this far counter-clockwise of where the estimate expects it
    float step = 2.0f * s_beta * t_dt;
    turnHeading( -( off > step ? step : off < -step ? -step : off ) );
  }
}

// ---------------------------------------------------------------- samples

// The compass: a new reading replaces s_mag; none keeps the last; an overflow or a failed read drops it.
static void compass( uint64_t t_now ) {

  uint8_t m[9];
  if ( readMag( kMagSt1, m, sizeof m ) < 0 ) {

    if ( !s_magFailed ) {

      cz_log( "compass (AK09916 at 0x0C) does not answer: the heading follows the gyroscope" );
    }
    s_magFailed = true;
    s_magValid  = false;
    return;
  }
  s_magFailed = false;
  if ( !( m[0] & kMagDrdy ) ) {

    return;
  }
  if ( m[8] & kMagHofl ) {

    s_magValid = false;
    return;
  }
  s_mag[0]   = le16( m + 1 ) * kMagUt - s_magOffset[0];
  s_mag[1]   = -le16( m + 3 ) * kMagUt - s_magOffset[1];
  s_mag[2]   = -le16( m + 5 ) * kMagUt - s_magOffset[2];
  s_magValid = true;
  s_magUs    = t_now;
}

// The gyroscope's offset (°/s, from raw rates t_g): a window of kStillN still samples gives their mean. The store
// gets it when it moved by kOffsetMoved from what the store holds, at most once per kOffsetGapUs of a start.
static void learnOffset( const float t_a[3], const float t_g[3], uint64_t t_now ) {

  float an    = sqrtf( t_a[0] * t_a[0] + t_a[1] * t_a[1] + t_a[2] * t_a[2] );
  bool  still = fabsf( an - 1.0f ) < kStillG;
  for ( int k = 0; k < 3; ++k ) {

    still = still && fabsf( t_g[k] ) < kStillRate;
    if ( still && 0 == s_stillN ) {

      s_stillSum[k] = 0.0f;
      s_stillMin[k] = s_stillMax[k] = t_g[k];
    }
    if ( still ) {

      s_stillSum[k] += t_g[k];
      s_stillMin[k] = t_g[k] < s_stillMin[k] ? t_g[k] : s_stillMin[k];
      s_stillMax[k] = t_g[k] > s_stillMax[k] ? t_g[k] : s_stillMax[k];
      still         = s_stillMax[k] - s_stillMin[k] < kStillSpread;
    }
  }
  if ( !still ) {

    s_stillN = 0;
    return;
  }
  if ( ++s_stillN < kStillN ) {

    return;
  }
  s_stillN   = 0;
  bool moved = !s_offsetIsKept;
  for ( int k = 0; k < 3; ++k ) {

    s_offset[k] = s_stillSum[k] / (float)kStillN;
    moved       = moved || fabsf( s_offset[k] - s_offsetKept[k] ) > kOffsetMoved;
  }
  if ( moved && ( !s_offsetWritten || t_now - s_offsetUs >= kOffsetGapUs ) &&
       CZ_OK == cz_store_set( kOffsetKey, s_offset, sizeof s_offset ) ) {

    for ( int k = 0; k < 3; ++k ) {

      s_offsetKept[k] = s_offset[k];
    }
    s_offsetIsKept  = true;
    s_offsetWritten = true;
    s_offsetUs      = t_now;
  }
}

static void publish( const float t_a[3], const float t_g[3], float t_temp, bool t_compass ) {

  float w = s_q[0], x = s_q[1], y = s_q[2], z = s_q[3];
  if ( w < 0.0f ) {  // q and -q are the same turn: show the one with w >= 0

    w = -w, x = -x, y = -y, z = -z;
  }
  float sp      = 2.0f * ( w * y - x * z );
  sp            = sp > 1.0f ? 1.0f : sp < -1.0f ? -1.0f : sp;
  float heading = -kDeg * atan2f( 2.0f * ( w * z + x * y ), 1.0f - 2.0f * ( y * y + z * z ) );
  if ( heading < 0.0f ) {

    heading += 360.0f;
  }
  if ( heading >= 360.0f ) {

    heading -= 360.0f;
  }
  cz_out( CZ_OUT_ROLL, kDeg * atan2f( 2.0f * ( w * x + y * z ), 1.0f - 2.0f * ( x * x + y * y ) ) );
  cz_out( CZ_OUT_PITCH, kDeg * asinf( sp ) );
  cz_out( CZ_OUT_HEADING, heading + 0.0f );  // + 0: never -0
  cz_out_bool( CZ_OUT_COMPASS, t_compass );
  cz_out( CZ_OUT_QW, w );
  cz_out( CZ_OUT_QX, x );
  cz_out( CZ_OUT_QY, y );
  cz_out( CZ_OUT_QZ, z );
  cz_out( CZ_OUT_AX, t_a[0] );
  cz_out( CZ_OUT_AY, t_a[1] );
  cz_out( CZ_OUT_AZ, t_a[2] );
  cz_out( CZ_OUT_GX, t_g[0] );
  cz_out( CZ_OUT_GY, t_g[1] );
  cz_out( CZ_OUT_GZ, t_g[2] );
  static const int kMagOut[3] = { CZ_OUT_MX, CZ_OUT_MY, CZ_OUT_MZ };
  for ( int k = 0; k < 3; ++k ) {

    if ( t_compass ) {

      cz_out( kMagOut[k], s_mag[k] );
    }
    else {

      cz_out_invalid( kMagOut[k] );
    }
  }
  cz_out( CZ_OUT_TEMPERATURE, t_temp );
}

// Reads one sample, sets the orientation from it or fuses it, and publishes the outputs.
static int sample( void ) {

  uint8_t d[14];
  int     rc = readRegs( kRegSensors, d, sizeof d );
  if ( rc < 0 ) {

    return rc;
  }
  uint64_t now = cz_micros();
  float    a[3], g[3], rad[3];
  for ( int k = 0; k < 3; ++k ) {

    a[k] = be16( d + 2 * k ) / s_accelLsb;
    g[k] = be16( d + 6 + 2 * k ) / s_gyroLsb;
  }
  learnOffset( a, g, now );
  for ( int k = 0; k < 3; ++k ) {

    g[k] -= s_offset[k];
    rad[k] = g[k] / kDeg;
  }
  compass( now );
  bool          fresh = s_magValid && now - s_magUs <= kMagMaxAgeUs;
  const float * m     = fresh ? s_mag : NULL;
  if ( !s_aligned || ( fresh && !s_headingSet ) ) {

    align( a, m );  // the first sample, or the first compass reading after a start without one
  }
  else {

    float dt = (float)( now - s_lastUs ) * 1e-6f;
    if ( !( dt > 0.0f ) || dt > kDtMaxS ) {

      dt = CZ_PERIOD_MS * 0.001f;
    }
    fuse( rad, a, m, dt );
  }
  s_lastUs = now;
  publish( a, g, be16( d + 12 ) / 333.87f + 21.0f, fresh );
  return CZ_OK;
}

// ---------------------------------------------------------------- entry points

// WHO_AM_I, then the magnetometer's WIA1 and WIA2. The magnetometer sits on the chip's auxiliary bus, which joins the
// main bus only in bypass mode, and the chip comes up asleep with bypass off: it is woken and bypass set for that one
// read, then both are put back, so the chip is left as it was found.
int drv_detect( void ) {

  uint8_t who, pwr, pin, wia[2] = { 0, 0 };
  int     rc;
  if ( ( rc = bank( 0 ) ) < 0 ) return rc;
  if ( ( rc = readRegs( kRegWhoAmI, &who, 1 ) ) < 0 ) return rc;
  if ( kWhoAmI != who ) return CZ_ERR_CHECK;
  if ( ( rc = readRegs( kRegPwrMgmt1, &pwr, 1 ) ) < 0 ) return rc;
  if ( ( rc = readRegs( kRegIntPinCfg, &pin, 1 ) ) < 0 ) return rc;
  bool wake = 0 != ( pwr & kPwrSleep );
  bool join = 0 == ( pin & kBypassEn );
  if ( wake && ( rc = writeReg( kRegPwrMgmt1, (uint8_t)( pwr & ~kPwrSleep ) ) ) < 0 ) return rc;
  if ( join ) rc = writeReg( kRegIntPinCfg, (uint8_t)( pin | kBypassEn ) );
  int mag = rc < 0 ? rc : readMag( kMagWia1, wia, sizeof wia );
  if ( join ) writeReg( kRegIntPinCfg, pin );
  if ( wake ) writeReg( kRegPwrMgmt1, pwr );
  if ( rc < 0 ) return rc;
  return mag >= 0 && 0x48 == wia[0] && 0x09 == wia[1] ? CZ_OK : CZ_ERR_CHECK;
}

int drv_init( void ) {

  // Statics first: a native build keeps them across starts.
  int ar         = (int)cz_param( CZ_PARAM_ACCEL_RANGE ) & 3;
  int gr         = (int)cz_param( CZ_PARAM_GYRO_RANGE ) & 3;
  s_accelLsb     = 16384.0f / (float)( 1 << ar );
  s_gyroLsb      = kGyroLsb[gr];
  s_beta         = cz_param( CZ_PARAM_BETA );
  s_beta         = s_beta > 0.0f ? s_beta : 0.0f;
  s_magOffset[0] = cz_param( CZ_PARAM_MAG_OFFSET_X );
  s_magOffset[1] = cz_param( CZ_PARAM_MAG_OFFSET_Y );
  s_magOffset[2] = cz_param( CZ_PARAM_MAG_OFFSET_Z );
  for ( int k = 0; k < 4; ++k ) {

    s_q[k] = 0 == k ? 1.0f : 0.0f;
  }
  for ( int k = 0; k < 3; ++k ) {

    s_mag[k] = 0.0f;
  }
  s_magValid   = false;
  s_magFailed  = false;
  s_magUs      = 0;
  s_lastUs     = 0;
  s_aligned    = false;
  s_headingSet = false;
  // The offset of the last start; a value out of range is not one of ours.
  s_offsetIsKept = (int)sizeof s_offsetKept == cz_store_get( kOffsetKey, s_offsetKept, sizeof s_offsetKept );
  for ( int k = 0; k < 3; ++k ) {

    s_offsetIsKept = s_offsetIsKept && fabsf( s_offsetKept[k] ) < kStillRate;
  }
  for ( int k = 0; k < 3; ++k ) {

    s_offsetKept[k] = s_offsetIsKept ? s_offsetKept[k] : 0.0f;
    s_offset[k]     = s_offsetKept[k];
  }
  s_offsetWritten = false;
  s_offsetUs      = 0;
  s_stillN        = 0;

  int rc;
  if ( ( rc = bank( 0 ) ) < 0 ) return rc;
  if ( ( rc = writeReg( kRegPwrMgmt1, kPwrReset ) ) < 0 ) return rc;
  for ( int k = 0; k < 5; ++k ) {

    cz_delay_us( 20000 );  // 100 ms for the reset, as the icm20948 driver waits
  }
  static const uint8_t kSetup[][2] = {
    { kRegBankSel, 0x00 },  { kRegPwrMgmt1, kPwrClkAuto },  // awake
    { kRegPwrMgmt2, 0x00 },                                  // accelerometer and gyroscope on
    { kRegUserCtrl, 0x00 }, { kRegIntPinCfg, kBypassEn },    // own I2C master off, magnetometer on the bus
  };
  for ( size_t k = 0; k < sizeof kSetup / sizeof kSetup[0]; ++k ) {

    if ( ( rc = writeReg( kSetup[k][0], kSetup[k][1] ) ) < 0 ) return rc;
  }
  if ( ( rc = bank( 2 ) ) < 0 ) return rc;
  if ( ( rc = writeReg( kRegGyroCfg1, (uint8_t)( kLowPass | gr << 1 ) ) ) < 0 ) return rc;
  if ( ( rc = writeReg( kRegAccelCfg, (uint8_t)( kLowPass | ar << 1 ) ) ) < 0 ) return rc;
  if ( ( rc = bank( 0 ) ) < 0 ) return rc;
  // The AK09916 changes mode only from power-down, at least 100 µs later.
  if ( ( rc = writeMag( kMagCntl2, kMagOff ) ) < 0 ) return rc;
  cz_delay_us( 200 );
  if ( ( rc = writeMag( kMagCntl2, kMagCont100 ) ) < 0 ) return rc;
  cz_delay_us( 20000 );  // gyroscope start-up (35 ms) and the first compass reading
  cz_delay_us( 20000 );
  return sample();  // sets the orientation, so the first poll already fuses
}

int drv_poll( void ) { return sample(); }

// Compass off, then the chip to sleep as after power-on.
void drv_stop( void ) {

  writeMag( kMagCntl2, kMagOff );
  bank( 0 );
  writeReg( kRegPwrMgmt1, kPwrSleep | kPwrClkAuto );
}
