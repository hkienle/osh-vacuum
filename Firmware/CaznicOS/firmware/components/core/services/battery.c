// battery.c – INA237 access. ADCRANGE 1 (±40.96 mV, 1.25 µV per LSB → 1.25 mA per LSB at 1 mΩ), averaging 16 at
// 1052 µs conversion time (one full reading per 50 ms), SHUNT_CAL 4096, alert latch on. The setup is the one the
// V2 test firmware used on the board.
#include "services/battery.h"

#include <math.h>
#include <string.h>

#include "hal/hal.h"
#include "services/i2cbus.h"
#include "services/rails.h"

enum {
  REG_CONFIG = 0x00,
  REG_ADC    = 0x01,
  REG_CAL    = 0x02,
  REG_VSHUNT = 0x04,
  REG_VBUS   = 0x05,
  REG_TEMP   = 0x06,
  REG_DIAG   = 0x0B,
  REG_SOVL   = 0x0C,
  REG_MFR    = 0x3E,
};

enum {
  kCfgReset    = 0x8000,
  kCfgAdcRange = 0x0010,
  kAdcConfig   = 0xF000 | ( 5 << 9 ) | ( 5 << 6 ) | ( 5 << 3 ) | 2,  // continuous, 1052 µs, averaging 16
  kShuntCal    = 4096,
  kDiagLatch   = 0x8000,
  kMaxFails    = 3,
};

static const float kShuntLsbV = 1.25e-6f;  // V per VSHUNT LSB (ADCRANGE 1)
static const float kShuntOhm  = 0.001f;
static const float kBusLsbV   = 3.125e-3f;
static const float kUsbOnlyV  = 2.0f;

static battery_t m_state;
static bool      m_configured;
static uint32_t  m_railGen;
static uint32_t  m_retryAtMs;
static uint32_t  m_nextReadMs;
static uint32_t  m_lastGoodMs;
static bool      m_everGood;
static uint8_t   m_fails;
static float     m_ocpA = 20.0f;
static bool      m_ocpDirty;

static bool due( uint32_t t_now, uint32_t t_at ) { return (int32_t)( t_now - t_at ) >= 0; }

static err_t readReg( uint8_t t_reg, uint16_t * t_value ) {

  uint8_t b[2] = { 0, 0 };
  err_t   err  = i2cbusXfer( -1, kI2cInaAddr, &t_reg, 1, b, 2 );
  *t_value    = (uint16_t)( ( b[0] << 8 ) | b[1] );
  return err;
}

static err_t writeReg( uint8_t t_reg, uint16_t t_value ) {

  uint8_t b[3] = { t_reg, (uint8_t)( t_value >> 8 ), (uint8_t)t_value };
  return i2cbusXfer( -1, kI2cInaAddr, b, 3, NULL, 0 );
}

static uint16_t sovlRaw( float t_amps ) {

  float raw = t_amps * kShuntOhm / kShuntLsbV;
  return (uint16_t)( raw > 0x7FFF ? 0x7FFF : raw < 1 ? 1 : raw );
}

static err_t configure( void ) {

  uint16_t id  = 0;
  err_t    err = readReg( REG_MFR, &id );
  if ( ERR_OK != err || kInaManufacturer != id ) {

    return ERR_OK == err ? ERR_CHECK : err;
  }
  writeReg( REG_CONFIG, kCfgReset );
  i2cbusWaitUs( 2000 );
  static const uint16_t kSetup[][2] = { { REG_CONFIG, kCfgAdcRange }, { REG_ADC, kAdcConfig },
                                        { REG_CAL, kShuntCal },       { REG_DIAG, kDiagLatch } };
  for ( size_t k = 0; k < sizeof kSetup / sizeof kSetup[0] && ERR_OK == err; ++k ) {

    err = writeReg( (uint8_t)kSetup[k][0], kSetup[k][1] );
  }
  uint16_t diag;
  err        = ERR_OK == err ? writeReg( REG_SOVL, sovlRaw( m_ocpA ) ) : err;
  err        = ERR_OK == err ? readReg( REG_DIAG, &diag ) : err;  // clears flags left from before the setup
  m_ocpDirty = false;
  return err;
}

void batteryInit( void ) {

  memset( &m_state, 0, sizeof m_state );
  m_state.ageMs = UINT32_MAX;
  m_configured  = false;
  m_railGen     = 0;
  m_retryAtMs   = 0;
  m_nextReadMs  = 0;
  m_everGood    = false;
  m_fails       = 0;
  m_ocpA        = 20.0f;
  m_ocpDirty    = false;
}

// Cell count from the resting voltage: the smallest count whose cell voltage is not above a full cell (4.25 V).
static uint8_t detectCells( float t_volts ) {

  for ( uint8_t n = kBatteryCellsMin; n <= kBatteryCellsMax; ++n ) {

    if ( t_volts / n <= 4.25f ) {

      return n;
    }
  }
  return kBatteryCellsMax;
}

static void publish( float t_v, float t_i, float t_die, uint32_t t_now ) {

  halCriticalEnter();
  m_state.present   = true;
  m_state.voltage   = t_v;
  m_state.current   = t_i;
  m_state.power     = t_v * t_i;
  m_state.dieC      = t_die;
  m_state.onBattery = t_v >= kUsbOnlyV;
  if ( !m_state.onBattery ) {

    m_state.cells = 0;  // battery removed: detect again when one is connected
  }
  else if ( !m_state.cells && fabsf( t_i ) < 0.5f ) {

    m_state.cells = detectCells( t_v );
  }
  halCriticalExit();
  m_lastGoodMs = t_now;
  m_everGood   = true;
}

static void readOnce( uint32_t t_now ) {

  uint16_t vs = 0, vb = 0, tc = 0;
  err_t    err = readReg( REG_VSHUNT, &vs );
  err          = ERR_OK == err ? readReg( REG_VBUS, &vb ) : err;
  err          = ERR_OK == err ? readReg( REG_TEMP, &tc ) : err;
  if ( ERR_OK != err ) {

    m_state.present = false;
    if ( ++m_fails >= kMaxFails ) {

      m_configured = false;  // set it up again once it answers
      m_retryAtMs  = t_now + kBatteryRetryMs;
    }
    return;
  }
  m_fails = 0;
  publish( vb * kBusLsbV, (int16_t)vs * kShuntLsbV / kShuntOhm, ( (int16_t)tc >> 4 ) * 0.125f, t_now );
}

// Setup after power-up or loss; false while the rail settles or the device does not answer.
static bool ensureConfigured( uint32_t t_now ) {

  if ( !railsOn( RAIL_3V3_EXT ) || railsOnForMs( RAIL_3V3_EXT ) < kRailSettleMs ) {

    m_configured    = false;
    m_state.present = false;
    return false;
  }
  if ( m_railGen != railsGeneration( RAIL_3V3_EXT ) ) {

    m_railGen    = railsGeneration( RAIL_3V3_EXT );
    m_configured = false;
    m_retryAtMs  = t_now;
  }
  if ( !m_configured && due( t_now, m_retryAtMs ) ) {

    m_configured    = ERR_OK == configure();
    m_state.present = m_configured;
    m_retryAtMs     = t_now + kBatteryRetryMs;
    m_fails         = 0;
    m_nextReadMs    = t_now + kBatteryPeriodMs;  // the first averaged conversion takes about one period
  }
  return m_configured;
}

void batteryStep( void ) {

  uint32_t now = halNowMs();
  if ( !ensureConfigured( now ) ) {

    return;
  }
  if ( m_ocpDirty ) {

    m_ocpDirty = ERR_OK != writeReg( REG_SOVL, sovlRaw( m_ocpA ) );
  }
  if ( due( now, m_nextReadMs ) ) {

    m_nextReadMs = now + kBatteryPeriodMs;
    readOnce( now );
  }
}

void batteryGet( battery_t * t_out ) {

  uint32_t now = halNowMs();
  halCriticalEnter();
  *t_out = m_state;
  halCriticalExit();
  t_out->ageMs = m_everGood ? now - m_lastGoodMs : UINT32_MAX;
  t_out->valid = m_everGood && t_out->ageMs <= kBatteryStaleMs;
}

void batterySetOcp( float t_amps ) {

  m_ocpA     = t_amps;
  m_ocpDirty = true;
}

float batteryOcp( void ) { return m_ocpA; }

err_t batteryReadAlert( uint16_t * t_diag ) {

  *t_diag = 0;
  if ( !railsOn( RAIL_3V3_EXT ) ) {

    return ERR_BUS;
  }
  return readReg( REG_DIAG, t_diag );
}

void batteryShutdown( void ) {

  if ( m_configured ) {

    writeReg( REG_ADC, kAdcConfig & 0x0FFF );  // MODE = 0: shutdown
    m_configured = false;
  }
}
