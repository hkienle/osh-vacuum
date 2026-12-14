// plant.c – The simulated board. The motor sees a drive level from the J61 signal (PWM duty, or a servo pulse when the
// rate is ≤ 500 Hz) only while MOT_EN is on and a battery is present; its speed follows with a first-order lag. The
// INA237 model has the registers the battery service uses and asserts ALERT (latched) when the shunt voltage exceeds
// SOVL, which pulls PWR_FLT_N low together with the injected load-switch faults.
#include "plant.h"

#include <math.h>
#include <string.h>

#include "fake_i2c.h"
#include "hal_host.h"

enum { kInaRegs = 0x40, kInaAddr = 0x45, kDiagLatch = 0x8000, kDiagShunt = 1 << 6, kDiagTemp = 1 << 7 };

typedef struct {
  uint16_t regs[kInaRegs];
  uint8_t  ptr;
} ina_model_t;

static plant_cfg_t m_cfg;
static ina_model_t m_ina;
static float       m_rpm;
static float       m_level;
static float       m_currentA;
static float       m_busV;
static double      m_pulses;  // fractional tacho pulses not yet counted

static void inaDefaults( void ) {

  memset( m_ina.regs, 0, sizeof m_ina.regs );
  m_ina.regs[0x01] = 0xFB68;  // ADC_CONFIG reset value
  m_ina.regs[0x0C] = 0x7FFF;  // SOVL
  m_ina.regs[0x3E] = 0x5449;  // MANUFACTURER_ID
  m_ina.regs[0x3F] = 0x2371;  // DEVICE_ID
}

static void inaWrite( uint8_t t_reg, uint16_t t_value ) {

  if ( 0x00 == t_reg && ( t_value & 0x8000 ) ) {

    inaDefaults();  // RST
    return;
  }
  if ( 0x0B == t_reg ) {

    t_value = ( m_ina.regs[0x0B] & 0x00FF ) | ( t_value & 0xFF00 );  // flags are read-only
  }
  if ( t_reg < kInaRegs && t_reg != 0x3E && t_reg != 0x3F ) {

    m_ina.regs[t_reg] = t_value;
  }
}

static err_t inaXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  (void)t_ctx;
  if ( !m_cfg.inaPresent ) {

    return ERR_NACK;
  }
  if ( t_wn >= 1 ) {

    m_ina.ptr = t_w[0] < kInaRegs ? t_w[0] : 0;
  }
  if ( t_wn >= 3 ) {

    inaWrite( m_ina.ptr, (uint16_t)( t_w[1] << 8 | t_w[2] ) );
  }
  for ( size_t k = 0; k < t_rn; ++k ) {

    t_r[k] = (uint8_t)( k % 2 ? m_ina.regs[m_ina.ptr] : m_ina.regs[m_ina.ptr] >> 8 );
  }
  if ( t_rn && 0x0B == m_ina.ptr && ( m_ina.regs[0x0B] & kDiagLatch ) ) {

    m_ina.regs[0x0B] &= 0xFF00;  // reading DIAG_ALRT clears the latched flags
  }
  return ERR_OK;
}

void plantReset( void ) {

  m_cfg = ( plant_cfg_t ){ .batteryV   = 24.0f,
                           .batteryOhm = 0.05f,
                           .ntcC       = 25.0f,
                           .chipC      = 35.0f,
                           .inaDieC    = 30.0f,
                           .tacho      = true,
                           .tachoPpr   = 2,
                           .inertiaS   = 0.4f,
                           .maxRpm     = 30000.0f,
                           .motorA     = 12.0f,
                           .brushA     = 1.5f,
                           .fault      = PLANT_FAULT_NONE,
                           .inaPresent = true };
  m_rpm      = 0;
  m_level    = 0;
  m_currentA = 0;
  m_busV     = 0;
  m_pulses   = 0;
  inaDefaults();
  fakeI2cAdd( -1, kInaAddr, inaXfer, NULL );
}

plant_cfg_t * plantCfg( void ) { return &m_cfg; }

// Drive level the motor controller sees, 0–100 %.
static float driveLevel( const host_board_t * t_b ) {

  if ( !t_b->motorEn || m_cfg.batteryV <= 0 || MOTSIG_PWM != t_b->sigMode || t_b->pwmFreqHz <= 0 ) {

    return 0;
  }
  if ( t_b->pwmFreqHz <= 500.0f ) {  // RC ESC: 1000–2000 µs

    float us = t_b->pwmDuty / t_b->pwmFreqHz * 1e6f;
    return fminf( 100.0f, fmaxf( 0.0f, ( us - 1000.0f ) / 10.0f ) );
  }
  return t_b->pwmDuty * 100.0f;
}

static void stepMotor( host_board_t * t_b, uint32_t t_dtMs ) {

  m_level   = driveLevel( t_b );
  float k   = fminf( 1.0f, (float)t_dtMs / ( fmaxf( m_cfg.inertiaS, 0.01f ) * 1000.0f ) );
  m_rpm    += ( m_level / 100.0f * m_cfg.maxRpm - m_rpm ) * k;
  m_rpm     = m_rpm < 1.0f && 0 == m_level ? 0 : m_rpm;
  m_pulses += (double)m_rpm / 60.0 * m_cfg.tachoPpr * t_dtMs / 1000.0;
  uint32_t whole = (uint32_t)m_pulses;
  m_pulses -= whole;
  t_b->tacho += m_cfg.tacho ? whole : 0;
}

static void stepElectrical( host_board_t * t_b ) {

  float speed = m_cfg.maxRpm > 0 ? m_rpm / m_cfg.maxRpm : 0;
  m_currentA  = t_b->motorEn && m_cfg.batteryV > 0 ? m_cfg.motorA * speed * speed : 0;
  m_currentA += t_b->brushEn && m_cfg.batteryV > 0 ? m_cfg.brushA : 0;
  // A short: past the highest peak limit (35 A) and still within what the INA237 reads (40.96 A).
  m_currentA += PLANT_FAULT_OVERCURRENT == m_cfg.fault && ( t_b->motorEn || t_b->brushEn ) ? 38.0f : 0;
  m_busV      = m_cfg.batteryV > 0 ? fmaxf( 0, m_cfg.batteryV - m_currentA * m_cfg.batteryOhm ) : 0.05f;
  if ( isnan( m_cfg.ntcC ) ) {

    t_b->ntcMv = 3250;  // open input: the ADC saturates
  }
  else {

    float ohm  = 10000.0f * expf( 3950.0f * ( 1.0f / ( m_cfg.ntcC + 273.15f ) - 1.0f / 298.15f ) );
    t_b->ntcMv = (uint32_t)lroundf( 3300.0f * ohm / ( ohm + 10000.0f ) );
  }
  t_b->chipC = m_cfg.chipC;
}

// INA237 conversion results and the shunt over-limit comparator.
static void stepIna( void ) {

  float shunt      = fmaxf( -32768.0f, fminf( 32767.0f, m_currentA * 800.0f ) );  // 1 mΩ, 1.25 µV per LSB
  m_ina.regs[0x04] = (uint16_t)(int16_t)shunt;
  m_ina.regs[0x05] = (uint16_t)lroundf( m_busV / 3.125e-3f );
  m_ina.regs[0x06] = (uint16_t)( (int16_t)lroundf( m_cfg.inaDieC / 0.125f ) << 4 );
  if ( (int16_t)m_ina.regs[0x04] > (int16_t)m_ina.regs[0x0C] ) {

    m_ina.regs[0x0B] |= kDiagShunt;
  }
  else if ( !( m_ina.regs[0x0B] & kDiagLatch ) ) {

    m_ina.regs[0x0B] &= (uint16_t)~kDiagShunt;  // transparent mode: follows the comparator
  }
}

void plantStep( uint32_t t_dtMs ) {

  host_board_t * b = halHostBoard();
  stepMotor( b, t_dtMs );
  stepElectrical( b );
  stepIna();
  bool alert = b->rails[RAIL_3V3_EXT] && m_cfg.inaPresent && ( m_ina.regs[0x0B] & ( kDiagShunt | kDiagTemp ) );
  bool sw3   = PLANT_FAULT_RAIL_3V3 == m_cfg.fault && b->rails[RAIL_3V3_EXT];
  bool sw5   = PLANT_FAULT_RAIL_5V == m_cfg.fault && b->rails[RAIL_5V_EXT];
  bool swMot = PLANT_FAULT_MOTOR_SWITCH == m_cfg.fault && ( b->motorEn || b->brushEn );
  halHostSetFaultLine( alert || sw3 || sw5 || swMot );
}

float plantRpm( void ) { return m_rpm; }

float plantLevel( void ) { return m_level; }

float plantCurrentA( void ) { return m_currentA; }

float plantBusV( void ) { return m_busV; }
