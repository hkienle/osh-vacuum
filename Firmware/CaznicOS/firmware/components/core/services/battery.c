// battery.c – INA237 access. ADCRANGE 1 (±40.96 mV, 1.25 µV per LSB → 1.25 mA per LSB at 1 mΩ), averaging 16 at
// 1052 µs conversion time (one full reading per 50 ms), SHUNT_CAL 4096, alert latch on. The setup is the one the
// V2 test firmware used on the board. The charge estimate runs with every reading (see battery.h).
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
static const float kSocLoadA  = 2.0f;  // above this the voltage sags too far to read the charge from it

// Li-ion resting voltage per cell → charge in %, linear between the points.
static const float kSocCurve[][2] = { { 3.00f, 0 },  { 3.45f, 10 }, { 3.68f, 40 },
                                      { 3.85f, 70 }, { 4.00f, 88 }, { 4.20f, 100 } };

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
static uint8_t   m_cellSetting;    // protect.cells, 0 = detect
static float     m_emptyV = 3.0f;  // protect.cell_min_v
static bool      m_packDirty;      // the pack facts changed: start the estimate again
static uint8_t   m_cellsDetected;
static uint32_t  m_socHoldUntilMs;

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
  m_state.ageMs    = UINT32_MAX;
  m_configured     = false;
  m_railGen        = 0;
  m_retryAtMs      = 0;
  m_nextReadMs     = 0;
  m_everGood       = false;
  m_fails          = 0;
  m_ocpA           = 20.0f;
  m_ocpDirty       = false;
  m_cellSetting    = 0;
  m_emptyV         = 3.0f;
  m_packDirty      = false;
  m_cellsDetected  = 0;
  m_socHoldUntilMs = 0;
  m_state.soc      = NAN;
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

static float curveSoc( float t_cellV ) {

  size_t last = sizeof kSocCurve / sizeof kSocCurve[0] - 1;
  if ( t_cellV <= kSocCurve[0][0] ) {

    return kSocCurve[0][1];
  }
  for ( size_t k = 1; k <= last; ++k ) {

    if ( t_cellV <= kSocCurve[k][0] ) {

      float f = ( t_cellV - kSocCurve[k - 1][0] ) / ( kSocCurve[k][0] - kSocCurve[k - 1][0] );
      return kSocCurve[k - 1][1] + f * ( kSocCurve[k][1] - kSocCurve[k - 1][1] );
    }
  }
  return kSocCurve[last][1];
}

// Charge at this resting cell voltage, rescaled so that the cut-off voltage reads 0 %.
static float restingSoc( float t_cellV, float t_emptyV ) {

  float lo  = curveSoc( t_emptyV );
  float soc = ( curveSoc( t_cellV ) - lo ) / ( 100.0f - lo ) * 100.0f;
  return soc < 0 ? 0 : soc > 100 ? 100 : soc;
}

// The next estimate from the previous one: the first reading is taken as it is, later ones are filtered; under load
// and for kBatterySocHoldMs after it the estimate holds.
static float nextSoc( float t_prev, float t_v, float t_i, uint8_t t_cells, float t_emptyV, uint32_t t_now ) {

  if ( t_v < kUsbOnlyV || !t_cells ) {

    return NAN;
  }
  if ( fabsf( t_i ) > kSocLoadA ) {

    m_socHoldUntilMs = t_now + kBatterySocHoldMs;
  }
  float raw = restingSoc( t_v / t_cells, t_emptyV );
  if ( isnan( t_prev ) ) {

    return raw;
  }
  if ( !due( t_now, m_socHoldUntilMs ) ) {

    return t_prev;
  }
  return t_prev + ( raw - t_prev ) * (float)kBatteryPeriodMs / (float)kBatterySocTauMs;
}

static void publish( float t_v, float t_i, float t_die, uint32_t t_now ) {

  halCriticalEnter();
  uint8_t setting = m_cellSetting;
  float   emptyV  = m_emptyV;
  bool    restart = m_packDirty;
  m_packDirty     = false;
  halCriticalExit();
  if ( t_v < kUsbOnlyV ) {

    m_cellsDetected = 0;  // battery removed: detect again when one is connected
  }
  else if ( !m_cellsDetected && fabsf( t_i ) < 0.5f ) {

    m_cellsDetected = detectCells( t_v );
  }
  uint8_t cells = setting ? setting : m_cellsDetected;
  float   prev  = restart || cells != m_state.cells ? NAN : m_state.soc;
  float   soc   = nextSoc( prev, t_v, t_i, cells, emptyV, t_now );
  halCriticalEnter();
  m_state.present   = true;
  m_state.voltage   = t_v;
  m_state.current   = t_i;
  m_state.power     = t_v * t_i;
  m_state.dieC      = t_die;
  m_state.onBattery = t_v >= kUsbOnlyV;
  m_state.cells     = cells;
  m_state.soc       = soc;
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

void batterySetPack( uint8_t t_cells, float t_emptyV ) {

  halCriticalEnter();
  m_packDirty   = m_packDirty || t_cells != m_cellSetting || t_emptyV != m_emptyV;
  m_cellSetting = t_cells;
  m_emptyV      = t_emptyV;
  halCriticalExit();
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
